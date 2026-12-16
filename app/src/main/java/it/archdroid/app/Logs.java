package it.archdroid.app;

import android.content.Context;
import android.util.Log;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;
import java.util.TimeZone;

/** Per-component append-only logs in files/logs, mirrored to logcat tag ArchDroid. */
final class Logs {
    static final String TAG = "ArchDroid";
    private Logs() {}

    static synchronized void write(Context context, String component, String message) {
        Log.i(TAG, component + ": " + message);
        File directory = new File(context.getFilesDir(), "logs");
        if (!directory.isDirectory() && !directory.mkdirs()) return;
        SimpleDateFormat format = new SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss'Z'", Locale.ROOT);
        format.setTimeZone(TimeZone.getTimeZone("UTC"));
        try (FileOutputStream out = new FileOutputStream(new File(directory, component + ".log"), true)) {
            out.write((format.format(new Date()) + " " + message + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (Exception error) {
            Log.e(TAG, "Cannot write " + component + ".log", error);
        }
    }
}
