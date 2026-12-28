package it.archdroid.app;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.os.IBinder;
import android.os.StatFs;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;
import android.text.InputType;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.PopupMenu;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import com.termux.terminal.TerminalSession;
import com.termux.terminal.TerminalSessionClient;
import com.termux.view.TerminalView;
import com.termux.view.TerminalViewClient;
import java.util.Locale;

/** Installer screen while the rootfs is missing, terminal screen afterwards. */
public final class MainActivity extends Activity implements ArchService.Ui, TerminalViewClient, TerminalSessionClient {
    private ArchService service;
    private String run;
    private boolean autoInstall, readyLogged, wantTerminal, wantPanel;
    private DisplayView desktopView;
    private TextView desktopStatus;
    private LinearLayout desktopSplit;
    private TouchpadView touchpad;
    private int keyboardHeight;
    private TextView panelStatus;
    private RadioGroup loginUsers;
    private LinearLayout root;
    private TextView status, log;
    private ProgressBar progress;
    private Button installButton;
    private LinearLayout extrasView;
    private final java.util.Map<String, CheckBox> extraBoxes = new java.util.LinkedHashMap<>();
    private ScrollView logScroll;
    private TerminalView terminal;
    private Button ctrlButton, altButton;
    private boolean ctrl, alt;
    private int textSize;

    private final ServiceConnection connection = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName name, IBinder binder) {
            service = ((ArchService.Local) binder).service();
            service.attach(MainActivity.this);
            service.delegate = MainActivity.this;
            render();
        }
        @Override public void onServiceDisconnected(ComponentName name) { service = null; }
    };

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        run = getIntent().getStringExtra("run_id");
        if (run == null) run = "manual-" + System.currentTimeMillis();
        autoInstall = getIntent().getBooleanExtra("auto_install", false);
        wantPanel = getIntent().getBooleanExtra("panel", false);
        Log.i(Logs.TAG, "START run=" + run + " versionCode=" + BuildConfig.VERSION_CODE);
        textSize = (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, 15, getResources().getDisplayMetrics());
        root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.BLACK);
        // targetSdk 35 is edge-to-edge: keep content clear of bars, cutout and keyboard.
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            // The desktop is full screen and the soft keyboard overlaps it (no KWin resize).
            if (desktopView != null) {
                view.setPadding(0, 0, 0, 0);
                keyboardHeight = insets.getInsets(WindowInsets.Type.ime()).bottom;
                placeTouchpad();
                return WindowInsets.CONSUMED;
            }
            Insets i = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
            view.setPadding(i.left, i.top, i.right, i.bottom);
            return WindowInsets.CONSUMED;
        });
        setContentView(root);
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, 1);
        Intent intent = new Intent(this, ArchService.class);
        startForegroundService(intent);
        bindService(intent, connection, Context.BIND_AUTO_CREATE);
    }

    @Override protected void onDestroy() {
        if (service != null) { service.attach(null); service.delegate = null; }
        unbindService(connection);
        super.onDestroy();
    }

    // ---- screen selection ------------------------------------------------

    private void render() {
        if (service == null) return;
        if (!service.runtime().desktopInstalled() || service.state() == ArchService.State.INSTALLING) showInstaller();
        else if (wantTerminal) showTerminal();
        else if (wantPanel) showPanel();
        else if (service.desktop() == ArchService.Desktop.STARTING || service.desktop() == ArchService.Desktop.RUNNING) showDesktop();
        else if (service.takeResume()) { service.startDesktop(); showDesktop(); }
        else showLogin();
    }

    /** Drops the current screen's views; each show* method builds its own. */
    private void clearScreen() {
        root.removeAllViews();
        terminal = null;
        status = null;
        panelStatus = null;
        loginUsers = null;
        desktopStatus = null;
        if (desktopView != null) {
            desktopView = null;
            desktopSplit = null;
            touchpad = null;
            getWindow().getInsetsController().show(WindowInsets.Type.systemBars());
        }
        root.requestApplyInsets();
    }

    // ---- desktop ------------------------------------------------------------

    private void showDesktop() {
        if (desktopView != null) { desktopChanged(); return; }
        clearScreen();
        android.widget.FrameLayout frame = new android.widget.FrameLayout(this);
        desktopView = new DisplayView(this, service.displaySocket(), new DisplayView.Listener() {
            @Override public void firstFrame() { if (desktopStatus != null) desktopStatus.setVisibility(View.GONE); }
            @Override public void scaleChanged(String scale) { if (service != null) service.setScale(scale); }
            @Override public void toggleTouchpad() { MainActivity.this.toggleTouchpad(); }
        });
        frame.addView(desktopView, new android.widget.FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        frame.addView(desktopView.cursor, new android.widget.FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        desktopStatus = new TextView(this);
        desktopStatus.setTextSize(18);
        desktopStatus.setTextColor(Color.LTGRAY);
        desktopStatus.setGravity(Gravity.CENTER);
        frame.addView(desktopStatus, new android.widget.FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        desktopSplit = new LinearLayout(this);
        touchpad = new TouchpadView(this, desktopView, this::toggleTouchpad);
        desktopSplit.addView(frame);
        desktopSplit.addView(touchpad);
        placeTouchpad();
        root.addView(desktopSplit, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        android.view.WindowInsetsController controller = getWindow().getInsetsController();
        controller.hide(WindowInsets.Type.systemBars());
        controller.setSystemBarsBehavior(android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        root.requestApplyInsets();
        desktopView.requestFocus();
        ready("desktop");
        if (powerManager().isPowerSaveMode())
            android.widget.Toast.makeText(this, "Risparmio energetico acceso: il desktop può essere lento", android.widget.Toast.LENGTH_LONG).show();
        desktopChanged();
    }

    // ---- touchpad --------------------------------------------------------------

    private static final int TOUCHPAD_MIN = 10, TOUCHPAD_MAX = 50;

    private android.content.SharedPreferences settings() { return getSharedPreferences("archdroid", MODE_PRIVATE); }

    private int touchpadPercent() {
        return Math.max(TOUCHPAD_MIN, Math.min(TOUCHPAD_MAX, settings().getInt("touchpad_percent", 15)));
    }

    private void toggleTouchpad() {
        settings().edit().putBoolean("touchpad", !settings().getBoolean("touchpad", false)).apply();
        placeTouchpad();
    }

    /**
     * The touchpad takes a slice off the longer side: right in landscape, bottom in portrait. The
     * desktop gets the rest as its new screen size (surfaceChanged), so nothing is covered.
     */
    private void placeTouchpad() {
        if (desktopSplit == null) return;
        boolean on = settings().getBoolean("touchpad", false);
        boolean portrait = getResources().getConfiguration().orientation == android.content.res.Configuration.ORIENTATION_PORTRAIT;
        int percent = touchpadPercent();
        desktopSplit.setOrientation(portrait ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        for (int i = 0; i < 2; i++)
            desktopSplit.getChildAt(i).setLayoutParams(new LinearLayout.LayoutParams(
                portrait ? ViewGroup.LayoutParams.MATCH_PARENT : 0, portrait ? 0 : ViewGroup.LayoutParams.MATCH_PARENT,
                i == 0 ? 100 - percent : percent));
        touchpad.setKeys(settings().getBoolean("touchpad_meta", false), settings().getBoolean("touchpad_lock", false), settings().getBoolean("touchpad_number", false));
        touchpad.setVisibility(on ? View.VISIBLE : View.GONE);
        if (!on) desktopView.hidePointer();
        // The soft keyboard covers the bottom of the screen: keep the pad's buttons above it.
        touchpad.setPadding(0, 0, 0, portrait ? 0 : keyboardHeight);
        touchpad.setTranslationY(portrait ? -keyboardHeight : 0);
        touchpad.invalidate();
    }

    @Override public void onConfigurationChanged(android.content.res.Configuration config) {
        super.onConfigurationChanged(config);
        placeTouchpad();
    }

    private void chooseTouchpad() {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(24), dp(12), dp(24), 0);
        CheckBox on = new CheckBox(this);
        on.setText("Mostra il touchpad accanto al desktop");
        on.setTextSize(17);
        on.setChecked(settings().getBoolean("touchpad", false));
        box.addView(on);
        TextView keysTitle = new TextView(this);
        keysTitle.setText("Tasti aggiuntivi sul touchpad");
        keysTitle.setTextSize(16);
        keysTitle.setPadding(0, dp(12), 0, dp(4));
        box.addView(keysTitle);
        String[][] groups = {{"touchpad_meta", "META KEYS: ESC, WIN, ~, CTRL, ALT, STAMPA"}, {"touchpad_lock", "LOCK: Caps, Num, Scroll"},
            {"touchpad_number", "NUMBER KEYS: Ins, Canc, Home, Fine, Pag↑, Pag↓, tastierino"}};
        CheckBox[] keys = new CheckBox[groups.length];
        for (int i = 0; i < groups.length; i++) {
            keys[i] = new CheckBox(this);
            keys[i].setText(groups[i][1]);
            keys[i].setTextSize(16);
            keys[i].setChecked(settings().getBoolean(groups[i][0], false));
            box.addView(keys[i]);
        }
        TextView warning = new TextView(this);
        warning.setTextSize(14);
        warning.setTextColor(COLOR_WARN);
        TextView size = new TextView(this);
        size.setTextSize(16);
        size.setPadding(0, dp(16), 0, dp(8));
        android.widget.SeekBar bar = new android.widget.SeekBar(this);
        bar.setMax((TOUCHPAD_MAX - TOUCHPAD_MIN) / 5);
        android.widget.SeekBar.OnSeekBarChangeListener changed = new android.widget.SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(android.widget.SeekBar b, int value, boolean user) {
                size.setText("Dimensione: " + (TOUCHPAD_MIN + value * 5) + "% dello schermo");
                String text = smallKeys(TOUCHPAD_MIN + value * 5, keys[0].isChecked(), keys[1].isChecked(), keys[2].isChecked());
                warning.setText(text);
                warning.setVisibility(text.isEmpty() ? View.GONE : View.VISIBLE);
            }
            @Override public void onStartTrackingTouch(android.widget.SeekBar b) { }
            @Override public void onStopTrackingTouch(android.widget.SeekBar b) { }
        };
        bar.setOnSeekBarChangeListener(changed);
        bar.setProgress((touchpadPercent() - TOUCHPAD_MIN) / 5);
        changed.onProgressChanged(bar, bar.getProgress(), false);
        for (CheckBox key : keys) key.setOnCheckedChangeListener((view, checked) -> changed.onProgressChanged(bar, bar.getProgress(), false));
        box.addView(size);
        box.addView(bar);
        box.addView(warning);
        TextView help = new TextView(this);
        help.setTextSize(14);
        help.setPadding(0, dp(16), 0, 0);
        help.setText("In orizzontale sta a destra, in verticale in basso.\nNel desktop si apre e si chiude con un tocco a 4 dita; si chiude anche con la × sul touchpad."
            + "\nCTRL e ALT: un tocco vale per il tasto o clic successivo, un secondo tocco li blocca, un terzo li libera; tenuti premuti funzionano come su una tastiera."
            + "\nIl tastierino scrive le cifre con Num Lock acceso.");
        box.addView(help);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        new android.app.AlertDialog.Builder(this)
            .setTitle("Touchpad")
            .setView(scroll)
            .setPositiveButton("Salva", (dialog, which) -> settings().edit()
                .putBoolean("touchpad", on.isChecked())
                .putBoolean(groups[0][0], keys[0].isChecked())
                .putBoolean(groups[1][0], keys[1].isChecked())
                .putBoolean(groups[2][0], keys[2].isChecked())
                .putInt("touchpad_percent", TOUCHPAD_MIN + bar.getProgress() * 5).apply())
            .setNegativeButton("Annulla", null)
            .show();
    }

    /** Warning for the touchpad's settings: with this size some keys are too small for a finger. */
    private String smallKeys(int percent, boolean meta, boolean lock, boolean number) {
        android.graphics.Rect screen = getWindowManager().getMaximumWindowMetrics().getBounds();
        float density = getResources().getDisplayMetrics().density;
        float longer = Math.max(screen.width(), screen.height()) / density, shorter = Math.min(screen.width(), screen.height()) / density;
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < 2; i++) {
            int enough = percent;
            while (enough <= TOUCHPAD_MAX) {
                float slice = longer * enough / 100;
                if ((i == 0 ? new PadLayout(slice, shorter, meta, lock, number) : new PadLayout(shorter, slice, meta, lock, number)).comfortable()) break;
                enough += 5;
            }
            if (enough == percent) continue;
            if (text.length() > 0) text.append('\n');
            text.append("⚠ In ").append(i == 0 ? "orizzontale" : "verticale").append(" i tasti saranno piccoli: ")
                .append(enough <= TOUCHPAD_MAX ? "consigliato almeno " + enough + "%." : "attiva meno gruppi.");
        }
        return text.toString();
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        // Launcher tap = go to the desktop; the notification opens the panel instead.
        wantPanel = intent.getBooleanExtra("panel", false);
        if (!wantPanel) wantTerminal = false;
        render();
    }

    @Override public void onBackPressed() {
        if (wantTerminal) { wantTerminal = false; wantPanel = true; terminal = null; render(); }
        else if (desktopView != null) { wantPanel = true; render(); }
        else if (wantPanel) { wantPanel = false; render(); }
        else super.onBackPressed();
    }

    // ---- login (guest user for the desktop) ----------------------------------

    /** Restarts with the user chosen at the last login; without one, the login screen asks. */
    private void startDesktopIfChosen() {
        if (service.user() != null) service.startDesktop();
        render();
    }

    /** Shown whenever the desktop is not running: pick the guest user Plasma runs as. */
    private void showLogin() {
        clearScreen();
        LinearLayout col = column();
        col.addView(heading("ArchDroid", "Accesso a KDE Plasma"));
        java.util.List<String> users = service.runtime().users();
        if (service.desktop() == ArchService.Desktop.FAILED)
            col.addView(callout("Ultimo avvio fallito: " + service.desktopMessage(), COLOR_ERROR), blockParams(12));
        col.addView(label("Scegli l'utente"));
        loginUsers = new RadioGroup(this);
        loginUsers.setPadding(0, dp(4), 0, dp(8));
        String chosen = service.user();
        if (chosen == null) chosen = users.size() > 1 ? users.get(1) : "root";
        for (int i = 0; i < users.size(); i++) {
            RadioButton option = new RadioButton(this);
            option.setId(View.generateViewId());
            option.setTag(users.get(i));
            option.setText(users.get(i).equals("root") ? "root  ·  amministratore di sistema, sconsigliato per il desktop" : users.get(i));
            option.setTextSize(18);
            option.setTextColor(Color.WHITE);
            option.setButtonTintList(android.content.res.ColorStateList.valueOf(COLOR_ACCENT));
            option.setPadding(dp(8), dp(10), 0, dp(10));
            loginUsers.addView(option);
            if (users.get(i).equals(chosen)) loginUsers.check(option.getId());
        }
        col.addView(loginUsers);
        if (users.size() == 1)
            col.addView(callout("Non c'è ancora un utente normale: creane uno con \"Nuovo utente…\" (sarà amministratore con sudo).", COLOR_WARN), blockParams(12));
        col.addView(callout("Prima di entrare apri il Pannello di controllo per le configurazioni più importanti: "
            + "scala del desktop, prestazioni e batteria, permessi per audio e fotocamera.", COLOR_ACCENT), blockParams(20));
        if (powerManager().isPowerSaveMode())
            col.addView(callout("Il risparmio energetico del tablet è acceso: il desktop sarà più lento. "
                + "Si spegne da Pannello di controllo, Prestazioni e batteria.", COLOR_WARN), blockParams(20));
        Button enter = button("Entra", true);
        enter.setOnClickListener(view -> {
            View checked = loginUsers.findViewById(loginUsers.getCheckedRadioButtonId());
            if (checked == null) return;
            service.setUser((String) checked.getTag());
            wantPanel = false;
            service.startDesktop();
            render();
        });
        col.addView(enter, blockParams(12));
        Button panel = button("Pannello di controllo", false);
        panel.setOnClickListener(view -> { wantPanel = true; render(); });
        col.addView(panel, blockParams(12));
        Button create = button("Nuovo utente…", false);
        create.setOnClickListener(view -> newUser());
        col.addView(create, blockParams(28));
        col.addView(label("Gesti sul desktop"), blockParams(8));
        col.addView(gestureHelp(), blockParams(12));
        ready("login");
    }

    private void newUser() {
        LinearLayout form = new LinearLayout(this);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setPadding(dp(20), dp(8), dp(20), 0);
        EditText name = new EditText(this), password = new EditText(this), again = new EditText(this);
        name.setHint("nome utente (minuscolo, es. mario)");
        name.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD);
        password.setHint("password (serve per sudo)");
        again.setHint("ripeti la password");
        for (EditText field : new EditText[] {password, again}) field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        TextView note = new TextView(this);
        note.setText("L'utente è amministratore: sudo è già configurato e chiede questa password. "
            + "Dopo 3 password errate sudo blocca l'utente per 10 minuti (anche con quella giusta).");
        note.setPadding(0, dp(8), 0, 0);
        form.addView(name); form.addView(password); form.addView(again); form.addView(note);
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("Nuovo utente amministratore").setView(form)
            .setNegativeButton("Annulla", null).setPositiveButton("Crea", null).create();
        dialog.setOnShowListener(shown -> dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(view -> {
            String user = name.getText().toString().trim(), secret = password.getText().toString();
            if (!ArchRuntime.validUserName(user)) { name.setError("minuscole, cifre, _ e -; deve iniziare con una lettera"); return; }
            if (service.runtime().users().contains(user)) { name.setError("esiste già"); return; }
            if (secret.isEmpty()) { password.setError("obbligatoria"); return; }
            if (!secret.equals(again.getText().toString())) { again.setError("non coincide"); return; }
            dialog.dismiss();
            AlertDialog wait = new AlertDialog.Builder(this).setTitle("Creazione di " + user + "…").setCancelable(false).show();
            new Thread(() -> {
                StringBuilder output = new StringBuilder();
                int code;
                try {
                    code = service.runtime().addUser(user, secret, line -> { output.append(line).append('\n'); Logs.write(this, "user", line); });
                } catch (Exception e) {
                    code = -1;
                    output.append(e);
                }
                int result = code;
                runOnUiThread(() -> {
                    wait.dismiss();
                    if (result == 0) { service.setUser(user); render(); }
                    else new AlertDialog.Builder(this).setTitle("Creazione dell'utente fallita (exit " + result + ")")
                        .setMessage(output.toString()).setPositiveButton("Chiudi", null).show();
                });
            }, "archdroid-useradd").start();
        }));
        dialog.show();
    }

    // ---- control panel / desktop ----------------------------------------

    private void showPanel() {
        if (panelStatus == null) {
            clearScreen();
            LinearLayout col = column();
            Button back = button("←  Indietro", false);
            back.setPadding(dp(20), 0, dp(24), 0);
            back.setOnClickListener(view -> onBackPressed());
            LinearLayout.LayoutParams place = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            place.bottomMargin = dp(16);
            col.addView(back, place);
            col.addView(heading("Pannello di controllo", "KDE Plasma su Arch Linux ARM"));
            col.addView(callout("Qui trovi le configurazioni di ArchDroid. Avvio, arresto e cambio utente si fanno dalla "
                + "schermata di accesso (o con \"Esci\" in Plasma). Indietro: torna al desktop o all'accesso.", COLOR_ACCENT), blockParams(16));
            panelStatus = new TextView(this);
            panelStatus.setTextSize(14);
            panelStatus.setTextColor(COLOR_MUTED);
            panelStatus.setPadding(0, 0, 0, dp(8));
            col.addView(panelStatus);
            String[][] items = {
                {"Scala desktop", "Dimensione di testi e finestre; si applica subito"},
                {"Touchpad", "Touchpad sullo schermo accanto al desktop: attivazione, dimensione, tasti aggiuntivi"},
                {"Audio e fotocamera", "Permessi Android per microfono e fotocamera nel desktop"},
                {"Prestazioni e batteria", "Evita che il risparmio energetico del tablet rallenti Linux"},
                {"Ripresa automatica", "Se Android chiude ArchDroid o riavvii il tablet, riapre i programmi che avevi"},
                {"Programmi aggiuntivi", "Compatibilità x86 (box64) e Steam"},
                {"Terminale", "Shell di Arch Linux, senza desktop"},
                {"Manuale", "Domande frequenti: app che non si aprono, lingua, aggiornamenti"},
                {"Stato del sistema", "Diagnostica e log"},
                {"Arresta tutto ed esci", "Chiude desktop, servizio e app"},
            };
            for (String[] item : items) {
                String label = item[0];
                View row = menuRow(label, item[1], label.startsWith("Arresta"));
                row.setOnClickListener(view -> {
                    switch (label) {
                        case "Scala desktop": chooseScale(); break;
                        case "Touchpad": chooseTouchpad(); break;
                        case "Audio e fotocamera": showMedia(); break;
                        case "Prestazioni e batteria": showPower(); break;
                        case "Ripresa automatica": chooseResume(); break;
                        case "Programmi aggiuntivi": chooseExtras(); break;
                        case "Terminale": wantTerminal = true; render(); break;
                        case "Manuale": showManual(); break;
                        case "Stato del sistema": showStatus(); break;
                        default: quit();
                    }
                });
                col.addView(row, blockParams(10));
            }
            ready("panel");
        }
        desktopChanged();
    }

    private void chooseResume() {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(24), dp(12), dp(24), 0);
        CheckBox on = new CheckBox(this);
        on.setText("Riprendi da dove ero");
        on.setTextSize(17);
        on.setChecked(service.resumeEnabled());
        box.addView(on);
        section(box, "Che cosa fa", "Se il desktop viene interrotto (riavvio del tablet, app chiusa da Android), alla riapertura ArchDroid salta l'accesso, "
            + "avvia Plasma e riapre i programmi con le finestre al loro posto.");
        section(box, "Che cosa si perde", "Il lavoro non salvato e ciò che era in corso: comandi nel terminale, compilazioni, download, giochi. Salva spesso.");
        section(box, "Quando non si attiva", "Se esci da Plasma o usi \"Arresta tutto ed esci\", la volta dopo si riparte dall'accesso.");
        new AlertDialog.Builder(this).setTitle("Ripresa automatica").setView(box)
            .setPositiveButton("Salva", (dialog, which) -> service.setResume(on.isChecked()))
            .setNegativeButton("Annulla", null).show();
    }

    /** assets/manuale.md: "# " title, "## " question, ``` command block, `code` inline, else one paragraph per line. */
    private void showManual() {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(24), dp(8), dp(24), dp(16));
        String title = "Manuale";
        try (java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.InputStreamReader(
                getAssets().open("manuale.md"), java.nio.charset.StandardCharsets.UTF_8))) {
            StringBuilder code = null;
            for (String line; (line = reader.readLine()) != null; ) {
                if (line.startsWith("```")) {
                    if (code == null) code = new StringBuilder();
                    else {
                        TextView block = manualText(code.toString().trim(), 15, dp(4));
                        block.setTypeface(Typeface.MONOSPACE);
                        block.setTextColor(Color.WHITE);
                        block.setBackgroundColor(COLOR_SURFACE);
                        block.setPadding(dp(12), dp(10), dp(12), dp(10));
                        box.addView(block, blockParams(10));
                        code = null;
                    }
                } else if (code != null) code.append(line).append('\n');
                else if (line.startsWith("## ")) {
                    TextView question = manualText(line.substring(3), 18, dp(18));
                    question.setTypeface(Typeface.DEFAULT_BOLD);
                    question.setTextColor(COLOR_ACCENT);
                    box.addView(question);
                } else if (line.startsWith("# ")) title = line.substring(2);
                else if (!line.isEmpty()) {
                    android.text.SpannableStringBuilder text = new android.text.SpannableStringBuilder();
                    String[] parts = line.split("`", -1);
                    for (int i = 0; i < parts.length; i++) {
                        int start = text.length();
                        text.append(parts[i]);
                        if (i % 2 == 1) text.setSpan(new android.text.style.TypefaceSpan("monospace"), start, text.length(), 0);
                    }
                    box.addView(manualText(text, 15, dp(4)));
                }
            }
        } catch (java.io.IOException problem) {
            box.addView(manualText("Manuale non leggibile: " + problem.getMessage(), 15, 0));
        }
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        new AlertDialog.Builder(this).setTitle(title).setView(scroll).setPositiveButton("Chiudi", null).show();
    }

    private TextView manualText(CharSequence text, int size, int top) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setPadding(0, top, 0, dp(6));
        view.setTextIsSelectable(true);
        return view;
    }

    /** One checkbox per optional program; installed ones are checked and disabled. */
    private LinearLayout extrasForm(java.util.Map<String, CheckBox> boxes) {
        LinearLayout form = new LinearLayout(this);
        form.setOrientation(LinearLayout.VERTICAL);
        for (String[] extra : ArchRuntime.EXTRAS) {
            boolean outdated = service.runtime().extraOutdated(extra[0]), installed = service.runtime().extraInstalled(extra[0]) && !outdated;
            CheckBox box = new CheckBox(this);
            box.setText(extra[1] + (installed ? " · installato" : outdated ? " · aggiornamento disponibile" : ""));
            box.setTextSize(16);
            box.setChecked(installed);
            box.setEnabled(!installed);
            TextView detail = new TextView(this);
            detail.setText(extra[2]);
            detail.setTextSize(13);
            detail.setTextColor(COLOR_MUTED);
            detail.setPadding(dp(34), 0, 0, dp(10));
            form.addView(box);
            form.addView(detail);
            if (!installed) boxes.put(extra[0], box);
        }
        return form;
    }

    private static java.util.List<String> checked(java.util.Map<String, CheckBox> boxes) {
        java.util.List<String> ids = new java.util.ArrayList<>();
        for (java.util.Map.Entry<String, CheckBox> entry : boxes.entrySet()) if (entry.getValue().isChecked()) ids.add(entry.getKey());
        return ids;
    }

    private void chooseExtras() {
        java.util.Map<String, CheckBox> boxes = new java.util.LinkedHashMap<>();
        LinearLayout form = extrasForm(boxes);
        form.setPadding(dp(20), dp(8), dp(20), 0);
        boolean busy = service.desktop() == ArchService.Desktop.RUNNING || service.desktop() == ArchService.Desktop.STARTING;
        TextView note = new TextView(this);
        note.setText(busy ? "Prima esci da Plasma: l'installazione può aggiornare anche i pacchetti di Arch."
            : "Serve la connessione. Possono essere aggiornati anche i pacchetti di Arch; utenti e file restano.");
        form.addView(note);
        AlertDialog.Builder dialog = new AlertDialog.Builder(this).setTitle("Programmi aggiuntivi").setView(form).setNegativeButton("Chiudi", null);
        if (!busy && !boxes.isEmpty()) dialog.setPositiveButton("Installa", (shown, which) -> {
            service.install(checked(boxes));
            render();
        });
        dialog.show();
    }

    private void showExtrasResult() {
        String result = service.takeExtrasResult();
        if (result != null) new AlertDialog.Builder(this).setTitle("Programmi aggiuntivi").setMessage(result).setPositiveButton("Chiudi", null).show();
    }

    /** The nested KWin takes its scale from the app (fractional-scale of archdroid-display). */
    private void chooseScale() {
        String[] values = ArchService.SCALES;
        String scale = service.scale();
        int current = java.util.Arrays.asList(values).indexOf(scale);
        String[] labels = new String[values.length];
        for (int i = 0; i < values.length; i++) labels[i] = values[i].replace('.', ',') + "×";
        new android.app.AlertDialog.Builder(this)
            .setTitle("Scala del desktop (ora " + scale.replace('.', ',') + "×)")
            .setSingleChoiceItems(labels, current, (dialog, which) -> {
                dialog.dismiss();
                String value = values[which];
                service.setScale(value);
                // Live through archdroid-display when Plasma runs; otherwise used at the next start.
                new Thread(() -> {
                    if (service.applyScaleLive(value)) return;
                    runOnUiThread(() -> {
                        if (service.desktop() == ArchService.Desktop.RUNNING) {
                            service.stopDesktop(); wantPanel = false; startDesktopIfChosen();
                        }
                    });
                }, "archdroid-scale").start();
            })
            .setNegativeButton("Annulla", null)
            .show();
    }

    @Override public void desktopChanged() {
        if (service == null) return;
        // Logout in Plasma (or a crash) ends the session: back to the login screen, which
        // also shows the error of a failed start. The last frame would otherwise stay frozen.
        if (desktopView != null && (service.desktop() == ArchService.Desktop.STOPPED || service.desktop() == ArchService.Desktop.FAILED)) {
            render();
            return;
        }
        String state;
        switch (service.desktop()) {
            case RUNNING: state = "in esecuzione"; break;
            case STARTING: state = "in avvio"; break;
            case FAILED: state = "errore"; break;
            default: state = "fermo";
        }
        String message = service.desktopMessage();
        String text = "Desktop " + state + (message == null || message.isEmpty() ? "" : " · " + message);
        if (panelStatus != null) panelStatus.setText(text);
        if (desktopStatus != null) {
            String hint = "\n\nIndietro: pannello di controllo · 2 dita: clic destro / scorri · 3 dita: tastiera · 4 dita: touchpad";
            if (service.desktop() == ArchService.Desktop.FAILED)
                desktopStatus.setText("Errore del desktop: " + service.desktopMessage() + "\n\nPremi Indietro per il pannello (Stato del sistema).");
            else desktopStatus.setText("Avvio di KDE Plasma...\n" + service.desktopMessage() + hint);
        }
    }

    private void showInstaller() {
        if (status == null) {
            clearScreen();
            int pad = dp(20);
            TextView title = new TextView(this);
            title.setText("ArchDroid — Arch Linux ARM su Android");
            title.setTextSize(24);
            title.setTextColor(Color.WHITE);
            title.setPadding(pad, pad, pad, dp(8));
            root.addView(title);
            status = new TextView(this);
            status.setTextSize(16);
            status.setTextColor(Color.LTGRAY);
            status.setPadding(pad, 0, pad, dp(8));
            root.addView(status);
            progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
            progress.setMax(1000);
            progress.setPadding(pad, 0, pad, dp(8));
            root.addView(progress, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            extraBoxes.clear();
            extrasView = extrasForm(extraBoxes);
            extrasView.setPadding(pad, 0, pad, 0);
            root.addView(extrasView);
            installButton = new Button(this);
            installButton.setOnClickListener(view -> { if (service != null) { service.install(checked(extraBoxes)); installChanged(); } });
            LinearLayout.LayoutParams wrap = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            wrap.leftMargin = pad;
            root.addView(installButton, wrap);
            log = new TextView(this);
            log.setTypeface(Typeface.MONOSPACE);
            log.setTextSize(12);
            log.setTextColor(Color.GREEN);
            log.setPadding(pad, dp(8), pad, pad);
            log.setTextIsSelectable(true);
            logScroll = new ScrollView(this);
            logScroll.addView(log);
            root.addView(logScroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
            ready("installer");
            if (autoInstall) { autoInstall = false; service.install(checked(extraBoxes)); }
        }
        installChanged();
    }

    @Override public void installChanged() {
        if (service == null) return;
        if (service.runtime().desktopInstalled() && service.state() != ArchService.State.INSTALLING) { render(); showExtrasResult(); return; }
        if (status == null) { showInstaller(); return; }
        ArchService.State state = service.state();
        long done = service.done(), total = service.total();
        long free = new StatFs(getFilesDir().getPath()).getAvailableBytes() >> 20;
        if (state == ArchService.State.INSTALLING) {
            String text = service.phase();
            if (total > 0) text += String.format(Locale.ROOT, ": %d / %d MiB (%.1f%%)", done >> 20, total >> 20, 100.0 * done / total);
            status.setText(text.isEmpty() ? "Avvio installazione..." : text);
            progress.setIndeterminate(total <= 0);
            if (total > 0) progress.setProgress((int) (1000 * done / total));
        } else if (state == ArchService.State.FAILED) {
            status.setText("Installazione fallita: " + service.failure());
            progress.setIndeterminate(false);
            progress.setProgress(0);
        } else {
            if (service.runtime().desktopPresent()) status.setText("I componenti del desktop vanno aggiornati a questa versione di ArchDroid, insieme ai pacchetti "
                + "di Arch. Utenti, file e programmi restano. Spazio libero: " + free + " MiB. Serve la connessione; bastano di solito pochi minuti.");
            else status.setText((service.runtime().installed() ? "Arch Linux è installato; manca il desktop KDE Plasma. "
                : "Verranno installati Arch Linux ARM (download ~0,9 GB) e KDE Plasma dai repository ufficiali (~1 GB). ")
                + "Spazio libero: " + free + " MiB (servono almeno 6 GB). Si consiglia il Wi-Fi; richiede 15-30 minuti.");
            progress.setIndeterminate(false);
            progress.setProgress(0);
        }
        progress.setVisibility(state == ArchService.State.INSTALLING ? View.VISIBLE : View.INVISIBLE);
        extrasView.setVisibility(state == ArchService.State.INSTALLING ? View.GONE : View.VISIBLE);
        installButton.setEnabled(state != ArchService.State.INSTALLING);
        installButton.setText(state == ArchService.State.FAILED ? "Riprova installazione" : service.runtime().desktopPresent() ? "Aggiorna" : "Installa");
        String text = service.installLog();
        if (!text.contentEquals(log.getText())) {
            log.setText(text);
            logScroll.post(() -> logScroll.fullScroll(View.FOCUS_DOWN));
        }
    }

    private void showTerminal() {
        if (terminal != null) return;
        TerminalSession session;
        try { session = service.startSession(); }
        catch (Exception error) {
            Log.e(Logs.TAG, "FAIL run=" + run, error);
            Logs.write(this, "runtime", "START FAILED " + error);
            new AlertDialog.Builder(this).setTitle("Avvio di Arch Linux fallito").setMessage(error.toString())
                .setPositiveButton("Chiudi", null).show();
            return;
        }
        clearScreen();
        terminal = new TerminalView(this, null);
        terminal.setTerminalViewClient(this);
        terminal.setTextSize(textSize);
        terminal.setTypeface(Typeface.MONOSPACE);
        terminal.setFocusable(true);
        terminal.setFocusableInTouchMode(true);
        terminal.setKeepScreenOn(true);
        terminal.attachSession(session);
        root.addView(terminal, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        root.addView(extraKeys(), new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        terminal.requestFocus();
        ready("terminal");
    }

    private void ready(String screen) {
        if (readyLogged && screen.equals("installer")) return;
        readyLogged = true;
        Logs.write(this, "android", "READY run=" + run + " versionCode=" + BuildConfig.VERSION_CODE + " screen=" + screen
            + " android=" + Build.VERSION.RELEASE + "/API" + Build.VERSION.SDK_INT + " device=" + Build.MANUFACTURER + " " + Build.MODEL);
    }

    // ---- extra keys ------------------------------------------------------

    private View extraKeys() {
        LinearLayout row = new LinearLayout(this);
        row.setBackgroundColor(0xff202020);
        String[] labels = {"⋮", "ESC", "TAB", "CTRL", "ALT", "←", "↓", "↑", "→", "HOME", "END", "PGUP", "PGDN", "-", "/", "|", "~", "⌨"};
        int[] codes = {0, KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_TAB, 0, 0, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_DOWN,
            KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_MOVE_HOME, KeyEvent.KEYCODE_MOVE_END,
            KeyEvent.KEYCODE_PAGE_UP, KeyEvent.KEYCODE_PAGE_DOWN, 0, 0, 0, 0, 0};
        for (int i = 0; i < labels.length; i++) {
            final String label = labels[i];
            final int code = codes[i];
            Button key = new Button(this, null, android.R.attr.borderlessButtonStyle);
            key.setText(label);
            key.setTextColor(Color.WHITE);
            key.setAllCaps(false);
            key.setMinWidth(dp(52));
            key.setMinimumWidth(dp(52));
            key.setFocusable(false);
            if (label.equals("CTRL")) ctrlButton = key;
            if (label.equals("ALT")) altButton = key;
            key.setOnClickListener(view -> {
                if (terminal == null) return;
                switch (label) {
                    case "CTRL": ctrl = !ctrl; modifiers(); break;
                    case "ALT": alt = !alt; modifiers(); break;
                    case "⌨": getSystemService(InputMethodManager.class).toggleSoftInput(InputMethodManager.SHOW_FORCED, 0); break;
                    case "⋮": menu(view); break;
                    default:
                        if (code != 0) {
                            int state = (ctrl ? KeyEvent.META_CTRL_ON : 0) | (alt ? KeyEvent.META_ALT_ON : 0);
                            terminal.handleKeyCode(code, state);
                        } else terminal.inputCodePoint(label.codePointAt(0), ctrl, alt);
                        ctrl = alt = false;
                        modifiers();
                }
            });
            row.addView(key, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, dp(44)));
        }
        HorizontalScrollView scroll = new HorizontalScrollView(this);
        scroll.setHorizontalScrollBarEnabled(false);
        scroll.addView(row);
        return scroll;
    }

    private void modifiers() {
        if (ctrlButton != null) ctrlButton.setTextColor(ctrl ? Color.CYAN : Color.WHITE);
        if (altButton != null) altButton.setTextColor(alt ? Color.CYAN : Color.WHITE);
    }

    private void menu(View anchor) {
        PopupMenu popup = new PopupMenu(this, anchor);
        popup.getMenu().add(0, 1, 0, "Incolla");
        popup.getMenu().add(0, 2, 0, "Stato del sistema");
        popup.getMenu().add(0, 3, 0, "Riavvia shell");
        popup.getMenu().add(0, 4, 0, "Arresta Arch Linux ed esci");
        popup.getMenu().add(0, 5, 0, "Reinstalla Arch Linux...");
        popup.setOnMenuItemClickListener(item -> {
            switch (item.getItemId()) {
                case 1: onPasteTextFromClipboard(terminal.getCurrentSession()); break;
                case 2: showStatus(); break;
                case 3: restartSession(); break;
                case 4: quit(); break;
                case 5:
                    new AlertDialog.Builder(this).setTitle("Reinstallare Arch Linux?")
                        .setMessage("Il rootfs attuale e TUTTI i dati al suo interno verranno eliminati definitivamente.")
                        .setNegativeButton("Annulla", null)
                        .setPositiveButton("Elimina e reinstalla", (dialog, which) -> {
                            service.stopDesktop();
                            service.stopSession();
                            service.runtime().marker.delete();
                            service.runtime().desktopMarker.delete();
                            terminal = null;
                            status = null;
                            render();
                        }).show();
                    break;
            }
            return true;
        });
        popup.show();
    }

    private void restartSession() {
        service.stopSession();
        terminal = null;
        render();
    }

    private void quit() {
        startService(new Intent(this, ArchService.class).setAction(ArchService.ACTION_STOP));
        finishAndRemoveTask();
    }

    private void showStatus() {
        TextView text = new TextView(this);
        text.setTypeface(Typeface.MONOSPACE);
        text.setTextIsSelectable(true);
        text.setPadding(dp(20), dp(12), dp(20), dp(12));
        text.setText("Raccolta diagnostica...");
        ScrollView scroll = new ScrollView(this);
        scroll.addView(text);
        new AlertDialog.Builder(this).setTitle("SYSTEM STATUS").setView(scroll).setPositiveButton("Chiudi", null).show();
        final ArchService target = service;
        new Thread(() -> {
            String report = Diagnostics.report(this, target);
            Logs.write(this, "android", "STATUS\n" + report);
            runOnUiThread(() -> text.setText(report));
        }, "archdroid-status").start();
    }

    @Override public void sessionFinished(int exitCode) {
        if (isFinishing() || isDestroyed()) return;
        new AlertDialog.Builder(this).setTitle("Shell terminata").setMessage("Exit code: " + exitCode)
            .setCancelable(false)
            .setPositiveButton("Riavvia", (dialog, which) -> restartSession())
            .setNegativeButton("Esci", (dialog, which) -> quit()).show();
    }

    // ---- audio and camera permissions (guided) ----------------------------------------

    private static final int REQUEST_MICROPHONE = 2, REQUEST_CAMERA = 3;
    private AlertDialog mediaDialog;
    private boolean microphoneRefused, cameraRefused;

    /** Explains what each Android permission gives the guest, with a button that asks for it. */
    private void showMedia() {
        if (mediaDialog != null) mediaDialog.dismiss();
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(24), dp(8), dp(24), 0);
        section(box, "Audio in uscita", "Attivo, senza permessi: il suono di Linux esce dal tablet "
            + "(in Plasma è il dispositivo «Android»).");
        boolean permitted = service.microphonePermitted();
        section(box, "Microfono", "Linux non può usare direttamente il microfono: lo registra ArchDroid e lo passa "
            + "a Plasma come «Microfono Android». Serve il permesso Android «Microfono». Mentre è acceso, "
            + "Android mostra l'indicatore del microfono.");
        Button action = new Button(this);
        action.setAllCaps(false);
        if (!permitted && microphoneRefused) {
            action.setText("Apri le impostazioni di ArchDroid");
            action.setOnClickListener(v -> startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                android.net.Uri.fromParts("package", getPackageName(), null))));
            note(box, "Il permesso è stato negato: abilitalo da Impostazioni → Autorizzazioni → Microfono.");
        } else if (!permitted) {
            action.setText("Abilita permesso per il microfono");
            action.setOnClickListener(v -> requestPermissions(new String[] {Manifest.permission.RECORD_AUDIO}, REQUEST_MICROPHONE));
        } else {
            boolean on = service.microphone();
            note(box, "Permesso concesso. Microfono per Linux: " + (on ? "ACCESO" : "spento") + ".");
            action.setText(on ? "Spegni il microfono per Linux" : "Accendi il microfono per Linux");
            action.setOnClickListener(v -> { service.setMicrophone(!on); showMedia(); });
        }
        box.addView(action);
        section(box, "Fotocamera", "Linux non può usare direttamente la fotocamera: la apre ArchDroid e passa "
            + "le immagini a Linux come webcam «Fotocamera Android» (PipeWire: Kamoso, browser, OBS). "
            + "La fotocamera si accende solo mentre un programma Linux la usa. Serve il permesso Android «Fotocamera».");
        if (service.cameraPermitted()) {
            note(box, "Permesso concesso: fotocamera disponibile per Linux. Per toglierla: Impostazioni → Autorizzazioni.");
        } else {
            Button cameraAction = new Button(this);
            cameraAction.setAllCaps(false);
            if (cameraRefused) {
                cameraAction.setText("Apri le impostazioni di ArchDroid");
                cameraAction.setOnClickListener(v -> startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                    android.net.Uri.fromParts("package", getPackageName(), null))));
                note(box, "Il permesso è stato negato: abilitalo da Impostazioni → Autorizzazioni → Fotocamera.");
            } else {
                cameraAction.setText("Abilita permesso per la fotocamera");
                cameraAction.setOnClickListener(v -> requestPermissions(new String[] {Manifest.permission.CAMERA}, REQUEST_CAMERA));
            }
            box.addView(cameraAction);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        mediaDialog = new AlertDialog.Builder(this).setTitle("Audio e fotocamera").setView(scroll)
            .setPositiveButton("Chiudi", null).show();
    }

    // ---- battery management (guided) ---------------------------------------------------

    private AlertDialog powerDialog;

    private android.os.PowerManager powerManager() { return getSystemService(android.os.PowerManager.class); }

    /** Android's and the maker's power saving slow Linux down: shows their state and opens their settings. */
    private void showPower() {
        if (powerDialog != null) powerDialog.dismiss();
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(24), dp(8), dp(24), 0);
        boolean saving = powerManager().isPowerSaveMode();
        section(box, "Risparmio energetico", saving
            ? "ACCESO: Android rallenta il processore e il desktop ne risente. Spegnilo mentre usi Linux."
            : "Spento: va bene così.");
        if (saving) powerButton(box, "Apri le impostazioni del risparmio energetico",
            new Intent(android.provider.Settings.ACTION_BATTERY_SAVER_SETTINGS), new Intent(android.provider.Settings.ACTION_SETTINGS));
        boolean exempt = powerManager().isIgnoringBatteryOptimizations(getPackageName());
        section(box, "Ottimizzazione della batteria", exempt
            ? "ArchDroid è escluso: va bene così."
            : "ArchDroid è soggetto all'ottimizzazione: con lo schermo spento o usando altre app, Android può limitare Linux "
                + "(download, compilazioni, musica). Escludendolo la batteria può durare meno.");
        Intent details = new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS, android.net.Uri.fromParts("package", getPackageName(), null));
        if (!exempt) powerButton(box, "Escludi ArchDroid dall'ottimizzazione",
            new Intent(android.provider.Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, android.net.Uri.fromParts("package", getPackageName(), null)),
            new Intent(android.provider.Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS));
        if (Build.MANUFACTURER.equalsIgnoreCase("honor")) {
            section(box, "Avvio delle app (HONOR)", "HONOR ha anche una gestione sua, che ArchDroid non può leggere. Nella schermata "
                + "di avvio delle app togli ArchDroid dalla gestione automatica e consenti l'esecuzione in background.");
            powerButton(box, "Apri la gestione dell'avvio delle app", new Intent("hihonor.intent.action.HSM_STARTUPAPP_MANAGER"), details);
        }
        section(box, "Batteria del tablet", "Se il produttore offre una modalità prestazioni, di solito è qui.");
        powerButton(box, "Apri le impostazioni della batteria", new Intent(Intent.ACTION_POWER_USAGE_SUMMARY), new Intent(android.provider.Settings.ACTION_SETTINGS));
        ScrollView scroll = new ScrollView(this);
        scroll.addView(box);
        powerDialog = new AlertDialog.Builder(this).setTitle("Prestazioni e batteria").setView(scroll).setPositiveButton("Chiudi", null).show();
    }

    /** Opens the first of the screens that exists here and may be opened by other apps. */
    private void powerButton(LinearLayout box, String text, Intent... screens) {
        Button action = new Button(this);
        action.setAllCaps(false);
        action.setText(text);
        action.setOnClickListener(view -> {
            for (Intent screen : screens) {
                try {
                    startActivity(screen);
                    return;
                } catch (android.content.ActivityNotFoundException | SecurityException e) {
                    Logs.write(this, "android", "settings screen: " + e);
                }
            }
        });
        box.addView(action);
    }

    private void section(LinearLayout box, String title, String text) {
        TextView head = new TextView(this);
        head.setText(title);
        head.setTextSize(18);
        head.setTypeface(Typeface.DEFAULT_BOLD);
        head.setPadding(0, dp(12), 0, dp(4));
        box.addView(head);
        note(box, text);
    }

    private void note(LinearLayout box, String text) {
        TextView body = new TextView(this);
        body.setText(text);
        body.setTextSize(15);
        box.addView(body);
    }

    @Override public void onRequestPermissionsResult(int code, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(code, permissions, results);
        if ((code != REQUEST_MICROPHONE && code != REQUEST_CAMERA) || service == null) return;
        boolean granted = results.length > 0 && results[0] == PackageManager.PERMISSION_GRANTED;
        // Refused without the rationale flag = "don't ask again": only the settings can grant it now.
        if (code == REQUEST_CAMERA) {
            cameraRefused = !granted && !shouldShowRequestPermissionRationale(Manifest.permission.CAMERA);
            if (granted) service.foregroundTypes();
        } else {
            microphoneRefused = !granted && !shouldShowRequestPermissionRationale(Manifest.permission.RECORD_AUDIO);
            if (granted) service.setMicrophone(true);
        }
        if (mediaDialog != null && mediaDialog.isShowing()) showMedia();
    }

    @Override protected void onResume() {
        super.onResume();
        // Back from the system settings: refresh what the permission screen shows.
        if (mediaDialog != null && mediaDialog.isShowing() && service != null) showMedia();
        if (powerDialog != null && powerDialog.isShowing()) showPower();
    }

    // ---- UI building blocks (login / panel) ------------------------------------

    private static final int COLOR_ACCENT = 0xff1793d1; // Arch blue
    private static final int COLOR_WARN = 0xffe0a030;
    private static final int COLOR_ERROR = 0xffe05050;
    private static final int COLOR_MUTED = 0xffa0a8b0;
    private static final int COLOR_SURFACE = 0xff1e2328;

    /** Scrollable column, centered and at most 720 dp wide (tablet landscape is very wide). */
    private LinearLayout column() {
        ScrollView scroll = new ScrollView(this);
        android.widget.FrameLayout frame = new android.widget.FrameLayout(this);
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(24), dp(32), dp(24), dp(32));
        int width = Math.min(getResources().getDisplayMetrics().widthPixels, dp(720));
        frame.addView(col, new android.widget.FrameLayout.LayoutParams(width, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER_HORIZONTAL));
        scroll.addView(frame);
        root.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        return col;
    }

    private View heading(String title, String subtitle) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(0, 0, 0, dp(20));
        TextView t = new TextView(this);
        t.setText(title);
        t.setTextSize(30);
        t.setTextColor(Color.WHITE);
        t.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        box.addView(t);
        TextView sub = new TextView(this);
        sub.setText(subtitle);
        sub.setTextSize(16);
        sub.setTextColor(COLOR_ACCENT);
        box.addView(sub);
        return box;
    }

    private TextView label(String text) {
        TextView t = new TextView(this);
        t.setText(text.toUpperCase(java.util.Locale.ROOT));
        t.setTextSize(13);
        t.setLetterSpacing(0.08f);
        t.setTextColor(COLOR_MUTED);
        t.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        return t;
    }

    /** Highlighted note: tinted box with a colored stripe on the left. */
    private View callout(String text, int color) {
        LinearLayout box = new LinearLayout(this);
        box.setBackground(rounded((color & 0x00ffffff) | 0x4d000000, 0));
        View stripe = new View(this);
        stripe.setBackgroundColor(color);
        box.addView(stripe, new LinearLayout.LayoutParams(dp(5), ViewGroup.LayoutParams.MATCH_PARENT));
        TextView t = new TextView(this);
        t.setText(text);
        t.setTextSize(17);
        t.setTextColor(Color.WHITE);
        t.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        t.setPadding(dp(16), dp(14), dp(16), dp(14));
        box.addView(t, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        box.setClipToOutline(true);
        return box;
    }

    private Button button(String text, boolean primary) {
        Button b = new Button(this, null, 0, android.R.style.Widget_Material_Button_Borderless);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextSize(17);
        b.setTextColor(Color.WHITE);
        b.setMinHeight(dp(56));
        b.setBackground(ripple(primary ? COLOR_ACCENT : COLOR_SURFACE, primary ? 0 : 0xff3a4148));
        return b;
    }

    /** Panel entry: title + one-line description, the whole row is clickable. */
    private View menuRow(String title, String description, boolean danger) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.VERTICAL);
        row.setPadding(dp(18), dp(14), dp(18), dp(14));
        row.setBackground(ripple(COLOR_SURFACE, danger ? 0xff6a3030 : 0xff3a4148));
        row.setClickable(true);
        row.setFocusable(true);
        TextView t = new TextView(this);
        t.setText(title);
        t.setTextSize(18);
        t.setTextColor(danger ? COLOR_ERROR : Color.WHITE);
        t.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        row.addView(t);
        TextView d = new TextView(this);
        d.setText(description);
        d.setTextSize(14);
        d.setTextColor(COLOR_MUTED);
        row.addView(d);
        return row;
    }

    /** Desktop gestures (DisplayView): shown on the login screen, where there is time to read them. */
    private View gestureHelp() {
        String[][] rows = {
            {"1 dito", "tocco = clic · trascina = scorri/sposta · tieni premuto e trascina = seleziona · tieni premuto e alza = menu"},
            {"2 dita", "tocco = clic destro · trascina = scorri · allarga o stringi = zoom"},
            {"3 dita", "tocco = mostra/nascondi la tastiera"},
            {"4 dita", "tocco = mostra/nascondi il touchpad"},
            {"Indietro", "dal desktop apre il Pannello di controllo"},
        };
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(18), dp(12), dp(18), dp(12));
        box.setBackground(rounded(COLOR_SURFACE, 0xff3a4148));
        for (String[] row : rows) {
            LinearLayout line = new LinearLayout(this);
            line.setPadding(0, dp(6), 0, dp(6));
            TextView key = new TextView(this);
            key.setText(row[0]);
            key.setTextSize(16);
            key.setTextColor(COLOR_ACCENT);
            key.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
            line.addView(key, new LinearLayout.LayoutParams(dp(110), ViewGroup.LayoutParams.WRAP_CONTENT));
            TextView value = new TextView(this);
            value.setText(row[1]);
            value.setTextSize(16);
            value.setTextColor(Color.WHITE);
            line.addView(value, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
            box.addView(line);
        }
        return box;
    }

    private LinearLayout.LayoutParams blockParams(int bottomDp) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.bottomMargin = dp(bottomDp);
        return params;
    }

    private android.graphics.drawable.GradientDrawable rounded(int fill, int stroke) {
        android.graphics.drawable.GradientDrawable shape = new android.graphics.drawable.GradientDrawable();
        shape.setColor(fill);
        shape.setCornerRadius(dp(12));
        if (stroke != 0) shape.setStroke(dp(1), stroke);
        return shape;
    }

    private android.graphics.drawable.Drawable ripple(int fill, int stroke) {
        return new android.graphics.drawable.RippleDrawable(android.content.res.ColorStateList.valueOf(0x40ffffff), rounded(fill, stroke), null);
    }

    private int dp(int value) { return (int) (value * getResources().getDisplayMetrics().density); }

    // ---- TerminalViewClient ---------------------------------------------

    @Override public float onScale(float scale) {
        if (scale < 0.9f || scale > 1.1f) {
            textSize = Math.max(dp(8), Math.min(dp(40), textSize + (scale > 1 ? dp(1) : -dp(1))));
            terminal.setTextSize(textSize);
            return 1.0f;
        }
        return scale;
    }
    @Override public void onSingleTapUp(MotionEvent event) {
        terminal.requestFocus();
        getSystemService(InputMethodManager.class).showSoftInput(terminal, 0);
    }
    @Override public boolean shouldBackButtonBeMappedToEscape() { return false; }
    @Override public boolean shouldEnforceCharBasedInput() { return true; }
    @Override public boolean shouldUseCtrlSpaceWorkaround() { return false; }
    @Override public boolean isTerminalViewSelected() { return true; }
    @Override public void copyModeChanged(boolean copyMode) { }
    @Override public boolean onKeyDown(int keyCode, KeyEvent event, TerminalSession session) { return false; }
    // Same signature as Activity.onKeyUp: keep the default, or the Back key never reaches onBackPressed.
    @Override public boolean onKeyUp(int keyCode, KeyEvent event) { return super.onKeyUp(keyCode, event); }
    @Override public boolean onLongPress(MotionEvent event) { return false; }
    @Override public boolean readControlKey() { return ctrl; }
    @Override public boolean readAltKey() { return alt; }
    @Override public boolean readShiftKey() { return false; }
    @Override public boolean readFnKey() { return false; }
    @Override public boolean onCodePoint(int codePoint, boolean ctrlDown, TerminalSession session) {
        if (ctrl || alt) root.post(() -> { ctrl = alt = false; modifiers(); });
        return false;
    }
    @Override public void onEmulatorSet() { }

    // ---- TerminalSessionClient (forwarded by ArchService) ----------------

    @Override public void onTextChanged(TerminalSession session) { if (terminal != null) terminal.onScreenUpdated(); }
    @Override public void onTitleChanged(TerminalSession session) { }
    @Override public void onSessionFinished(TerminalSession session) { }
    @Override public void onCopyTextToClipboard(TerminalSession session, String text) {
        getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("ArchDroid", text));
    }
    @Override public void onPasteTextFromClipboard(TerminalSession session) {
        ClipData clip = getSystemService(ClipboardManager.class).getPrimaryClip();
        if (clip == null || clip.getItemCount() == 0 || session == null || session.getEmulator() == null) return;
        CharSequence text = clip.getItemAt(0).coerceToText(this);
        if (text != null && text.length() > 0) session.getEmulator().paste(text.toString());
    }
    @Override public void onBell(TerminalSession session) { }
    @Override public void onColorsChanged(TerminalSession session) { }
    @Override public void onTerminalCursorStateChange(boolean state) { }
    @Override public Integer getTerminalCursorStyle() { return null; }
    @Override public void logError(String tag, String message) { Log.e(Logs.TAG, tag + ": " + message); }
    @Override public void logWarn(String tag, String message) { Log.w(Logs.TAG, tag + ": " + message); }
    @Override public void logInfo(String tag, String message) { Log.i(Logs.TAG, tag + ": " + message); }
    @Override public void logDebug(String tag, String message) { }
    @Override public void logVerbose(String tag, String message) { }
    @Override public void logStackTraceWithMessage(String tag, String message, Exception error) { Log.e(Logs.TAG, tag + ": " + message, error); }
    @Override public void logStackTrace(String tag, Exception error) { Log.e(Logs.TAG, tag, error); }
}
