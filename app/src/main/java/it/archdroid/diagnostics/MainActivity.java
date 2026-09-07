package it.archdroid.diagnostics;

import android.app.Activity;
import android.app.ActivityManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.os.StatFs;
import android.view.WindowManager;
import android.util.Log;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

public final class MainActivity extends Activity {
    private static final String TAG = "ArchDroid";
    private static final String REVISION = "cycle-2";
    private static native String nativeReport();

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        String run = getIntent().getStringExtra("run_id");
        if (run == null) run = "manual-" + System.currentTimeMillis();
        Log.i(TAG, "START run=" + run + " revision=" + REVISION + " pid=" + Process.myPid());
        String report;
        boolean ok = false;
        try {
            System.loadLibrary("diagnostics");
            String nativeInfo = nativeReport();
            if (!nativeInfo.startsWith("NDK_OK")) throw new IllegalStateException(nativeInfo);
            ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
            getSystemService(ActivityManager.class).getMemoryInfo(memory);
            long availableStorage = new StatFs(getFilesDir().getAbsolutePath()).getAvailableBytes();
            report = "ArchDroid Diagnostics\nRevision: " + REVISION
                + "\nVersion: " + BuildConfig.VERSION_NAME + " (" + BuildConfig.VERSION_CODE + ")"
                + "\nRun: " + run + "\nAndroid: " + Build.VERSION.RELEASE + " / API " + Build.VERSION.SDK_INT
                + "\nDevice: " + Build.MANUFACTURER + " " + Build.MODEL
                + "\nABI: " + String.join(", ", Build.SUPPORTED_ABIS)
                + "\nRAM available: " + memory.availMem + " bytes"
                + "\nPrivate storage available: " + availableStorage + " bytes\n" + nativeInfo
                + "\nLinux runtime: NOT STARTED\nLinux GPU: NOT TESTED\n";
            File directory = new File(getFilesDir(), "logs");
            if (!directory.isDirectory() && !directory.mkdirs()) throw new IllegalStateException("Cannot create logs");
            try (FileOutputStream out = new FileOutputStream(new File(directory, "android.log"), true)) {
                out.write((System.currentTimeMillis() + "\n" + report).getBytes(StandardCharsets.UTF_8));
            }
            Log.i(TAG, "NATIVE run=" + run + " " + nativeInfo);
            ok = true;
        } catch (Exception | LinkageError error) {
            report = "Diagnostics failed: " + error;
            Log.e(TAG, "FAIL run=" + run, error);
        }
        TextView text = new TextView(this);
        text.setTextSize(18);
        text.setPadding(32, 48, 32, 32);
        text.setText(report);
        text.setTextIsSelectable(true);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(text);
        setContentView(scroll);
        if (ok) Log.i(TAG, "READY run=" + run + " revision=" + REVISION + " versionCode=" + BuildConfig.VERSION_CODE);
    }
}
