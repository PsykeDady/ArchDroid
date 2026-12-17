package it.archdroid.app;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioRecord;
import android.media.AudioTrack;
import android.media.MediaRecorder;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructPollfd;
import java.io.File;
import java.io.FileDescriptor;

/**
 * Guest sound through Android. session.sh starts PipeWire with two pipe-tunnel nodes
 * (assets/guest/archdroid-audio.conf):
 *   audio-out  sink "Android": PipeWire writes S16LE 48 kHz stereo, played here by an AudioTrack;
 *   audio-in   source "Microfono Android": S16LE 48 kHz mono written here from an AudioRecord,
 *              only while the user enables it (RECORD_AUDIO granted).
 * Both FIFOs live in the guest's /tmp/archdroid-run and are opened non-blocking: PipeWire keeps
 * its own end open (O_RDWR) and drops data when a pipe is full, so neither side can stall.
 */
final class AudioBridge {
    static final int RATE = 48000;

    private final Context context;
    private final File out, in;
    private volatile boolean running, mic;
    private Thread player, recorder;

    AudioBridge(Context context, File runDir) {
        this.context = context;
        out = new File(runDir, "audio-out");
        in = new File(runDir, "audio-in");
    }

    synchronized void start() {
        if (running) return;
        running = true;
        player = new Thread(this::play, "archdroid-audio-out");
        player.start();
        if (mic) startRecorder();
    }

    synchronized void stop() {
        running = false;
        for (Thread t : new Thread[] {player, recorder}) if (t != null) t.interrupt();
        player = recorder = null;
    }

    /** Microphone on/off; recording runs only while the desktop runs and the permission is granted. */
    synchronized void setMicrophone(boolean on) {
        mic = on;
        if (!on && recorder != null) { recorder.interrupt(); recorder = null; }
        if (on && running) startRecorder();
    }

    private void startRecorder() {
        if (recorder != null && recorder.isAlive()) return;
        recorder = new Thread(this::record, "archdroid-audio-in");
        recorder.start();
    }

    private static void sleep(long ms) throws InterruptedException { Thread.sleep(ms); }

    private static void close(FileDescriptor fd) {
        if (fd == null) return;
        try { Os.close(fd); } catch (ErrnoException ignored) { }
    }

    /** True when {@code file} no longer names the FIFO open on {@code fd}. */
    private static boolean replaced(FileDescriptor fd, File file) {
        try {
            return Os.fstat(fd).st_ino != Os.stat(file.getPath()).st_ino;
        } catch (ErrnoException gone) {
            return true;
        }
    }

    // ---- guest -> speaker ------------------------------------------------------------------

    private void play() {
        byte[] buffer = new byte[4096];
        while (running && !Thread.currentThread().isInterrupted()) {
            FileDescriptor fd = null;
            AudioTrack track = null;
            try {
                if (!out.exists()) { sleep(500); continue; }
                fd = Os.open(out.getPath(), OsConstants.O_RDONLY | OsConstants.O_NONBLOCK, 0);
                int frame = 4, minimum = AudioTrack.getMinBufferSize(RATE, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
                track = new AudioTrack.Builder()
                    .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
                    .setAudioFormat(new AudioFormat.Builder().setSampleRate(RATE).setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                    .setBufferSizeInBytes(Math.max(minimum, RATE * frame / 10)) // ~100 ms
                    .setTransferMode(AudioTrack.MODE_STREAM)
                    .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
                    .build();
                Logs.write(context, "audio", "output: reading " + out);
                int carry = 0; // bytes of an incomplete frame kept at the start of buffer
                long lastData = 0;
                boolean playing = false;
                while (running && !Thread.currentThread().isInterrupted()) {
                    StructPollfd poll = new StructPollfd();
                    poll.fd = fd;
                    poll.events = (short) OsConstants.POLLIN;
                    Os.poll(new StructPollfd[] {poll}, 250);
                    if ((poll.revents & OsConstants.POLLIN) == 0) {
                        if ((poll.revents & OsConstants.POLLHUP) != 0) break; // PipeWire closed the FIFO
                        if (replaced(fd, out)) break; // a new session made a new FIFO
                        // Idle: release the speaker path (no hiss, Android may sleep the DSP).
                        if (playing && System.nanoTime() - lastData > 1_000_000_000L) { track.pause(); track.flush(); playing = false; carry = 0; }
                        continue;
                    }
                    int n;
                    try {
                        n = Os.read(fd, buffer, carry, buffer.length - carry);
                    } catch (ErrnoException e) {
                        if (e.errno == OsConstants.EAGAIN) continue;
                        throw e;
                    }
                    if (n <= 0) break; // EOF: writer gone, reopen
                    lastData = System.nanoTime();
                    int total = carry + n, aligned = total - total % frame;
                    if (!playing) { track.play(); playing = true; }
                    track.write(buffer, 0, aligned); // blocks at playback speed: paces the reader
                    carry = total - aligned;
                    if (carry > 0) System.arraycopy(buffer, aligned, buffer, 0, carry);
                }
            } catch (InterruptedException stop) {
                break;
            } catch (Exception e) {
                Logs.write(context, "audio", "output: " + e);
                try { sleep(1000); } catch (InterruptedException stop) { break; }
            } finally {
                if (track != null) track.release();
                close(fd);
            }
        }
    }

    // ---- microphone -> guest ---------------------------------------------------------------

    @SuppressWarnings("MissingPermission") // checked by the caller and again here
    private void record() {
        short[] samples = new short[RATE / 50]; // 20 ms mono
        byte[] bytes = new byte[samples.length * 2];
        while (running && mic && !Thread.currentThread().isInterrupted()) {
            FileDescriptor fd = null;
            AudioRecord record = null;
            try {
                if (context.checkSelfPermission(android.Manifest.permission.RECORD_AUDIO) != android.content.pm.PackageManager.PERMISSION_GRANTED) {
                    Logs.write(context, "audio", "microphone: RECORD_AUDIO not granted");
                    return;
                }
                if (!in.exists()) { sleep(500); continue; }
                fd = Os.open(in.getPath(), OsConstants.O_WRONLY | OsConstants.O_NONBLOCK, 0);
                int minimum = AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
                record = new AudioRecord(MediaRecorder.AudioSource.VOICE_RECOGNITION, RATE, AudioFormat.CHANNEL_IN_MONO,
                    AudioFormat.ENCODING_PCM_16BIT, Math.max(minimum, bytes.length * 4));
                if (record.getState() != AudioRecord.STATE_INITIALIZED) throw new IllegalStateException("AudioRecord not initialized");
                record.startRecording();
                Logs.write(context, "audio", "microphone: writing " + in);
                while (running && mic && !Thread.currentThread().isInterrupted()) {
                    int n = record.read(samples, 0, samples.length);
                    if (n <= 0) throw new IllegalStateException("AudioRecord.read " + n);
                    for (int i = 0; i < n; i++) { bytes[2 * i] = (byte) samples[i]; bytes[2 * i + 1] = (byte) (samples[i] >> 8); }
                    try {
                        Os.write(fd, bytes, 0, n * 2); // <= PIPE_BUF: all or nothing
                    } catch (ErrnoException e) {
                        if (e.errno != OsConstants.EAGAIN) throw e; // pipe full: PipeWire not reading, drop
                    }
                }
            } catch (InterruptedException stop) {
                break;
            } catch (Exception e) {
                Logs.write(context, "audio", "microphone: " + e);
                try { sleep(1000); } catch (InterruptedException stop) { break; }
            } finally {
                if (record != null) { try { record.stop(); } catch (IllegalStateException ignored) { } record.release(); }
                close(fd);
            }
        }
    }
}
