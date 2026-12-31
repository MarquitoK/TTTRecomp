package com.ijue30s.tttrecomp;

import android.app.*;
import android.content.*;
import android.database.Cursor;
import android.graphics.*;
import android.graphics.drawable.*;
import android.net.Uri;
import android.os.*;
import android.provider.OpenableColumns;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.zip.*;

// First screen: loads the game data, opens the game and runs the test codes.
public class Main extends Activity {
    static final int PICK = 1, SAVE = 2, LOAD = 3;
    LinearLayout home, console; TextView info, state; ProgressBar bar; Button load, play, tests, more, run; EditText code;
    volatile boolean busy; boolean shown; float d; Tests t; final Handler h = new Handler(Looper.getMainLooper());

    File root() { return new File(getFilesDir(), "ttt"); }
    File saves() { return new File(root(), "generated/src/save"); }
    boolean ready() { return new File(root(), ".listo").exists(); }

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b); d = getResources().getDisplayMetrics().density; t = new Tests(this, root());
        FrameLayout f = new FrameLayout(this); f.setBackground(new GradientDrawable(GradientDrawable.Orientation.TL_BR, new int[]{0xFF1B2136, 0xFF0C0E16})); f.setFocusableInTouchMode(true);
        home = new LinearLayout(this); home.setGravity(Gravity.CENTER); home.setPadding(px(40), px(16), px(40), px(16)); f.addView(home);
        ImageView im = new ImageView(this); im.setImageResource(R.drawable.icon); home.addView(im, new LinearLayout.LayoutParams(px(132), px(132)));
        LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(px(330), -2); p.leftMargin = px(48); home.addView(box, p);
        box.addView(title("TTTRecomp", 28)); info = new TextView(this); info.setTextSize(15); info.setTextColor(0xFFB8C0D4); info.setPadding(0, px(4), 0, px(10)); box.addView(info);
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal); bar.setMax(1000); box.addView(bar, new LinearLayout.LayoutParams(-1, -2));
        play = button(box, "Jugar", true, v -> start("", null)); load = button(box, "Cargar datos", true, v -> pick()); tests = button(box, "Pruebas", false, v -> open(true)); more = button(box, "Datos y partida", false, v -> menu());

        console = new LinearLayout(this); console.setPadding(px(24), px(14), px(24), px(14)); f.addView(console);
        code = new EditText(this); code.setTypeface(Typeface.MONOSPACE); code.setTextSize(12); code.setTextColor(0xFFDCE3F2); code.setGravity(Gravity.TOP | Gravity.START); code.setPadding(px(12), px(10), px(12), px(10)); code.setHorizontallyScrolling(true);
        code.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE | android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS); code.setBackground(shape(0xFF12151F)); console.addView(code, new LinearLayout.LayoutParams(0, -1, 1));
        LinearLayout c = new LinearLayout(this); c.setOrientation(LinearLayout.VERTICAL); LinearLayout.LayoutParams q = new LinearLayout.LayoutParams(px(190), -2); q.leftMargin = px(18); console.addView(c, q);
        c.addView(title("Pruebas", 20)); state = new TextView(this); state.setTextSize(13); state.setTextColor(0xFFB8C0D4); state.setPadding(0, px(2), 0, 0); c.addView(state);
        button(c, "Pegar", false, v -> paste()); run = button(c, "Iniciar", true, v -> run()); button(c, "Copiar informe", false, v -> copy()); button(c, "Volver", false, v -> open(false));
        setContentView(f); shown = b != null && b.getBoolean("shown"); if (b != null) code.setText(b.getString("code")); refresh();
    }
    @Override protected void onSaveInstanceState(Bundle b) { super.onSaveInstanceState(b); b.putBoolean("shown", shown); final String s = code.getText().toString(); b.putString("code", s.length() < 60000 ? s : ""); }
    int px(float v) { return (int) (v * d + 0.5f); }
    GradientDrawable shape(int c) { final GradientDrawable g = new GradientDrawable(); g.setCornerRadius(px(12)); g.setColor(c); return g; }
    TextView title(String s, int z) { final TextView v = new TextView(this); v.setText(s); v.setTextSize(z); v.setTextColor(0xFFFFB347); v.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD)); return v; }
    Button button(LinearLayout l, String s, boolean main, View.OnClickListener c) {
        Button b = new Button(this); b.setText(s); b.setAllCaps(false); b.setTextSize(16); b.setTextColor(main ? 0xFF1A1206 : 0xFFE8ECF6); b.setStateListAnimator(null); b.setOnClickListener(c);
        b.setBackground(new RippleDrawable(android.content.res.ColorStateList.valueOf(0x40FFFFFF), shape(main ? 0xFFFFB347 : 0xFF2B334D), null));
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, px(46)); p.topMargin = px(9); l.addView(b, p); return b;
    }
    void vis(View v, boolean on) { v.setVisibility(on ? View.VISIBLE : View.GONE); }
    void say(String s) { Toast.makeText(this, s, Toast.LENGTH_SHORT).show(); }
    void refresh() {
        final boolean r = ready(); info.setText(busy ? "Cargando datos" : r ? "Todo listo" : "Elige el archivo ttt_datos.bin");
        vis(bar, busy); vis(load, !busy && !r); vis(play, !busy && r); vis(tests, !busy && r); vis(more, !busy && r); vis(home, !shown); vis(console, shown);
    }
    void open(boolean on) { shown = on; if (on && code.length() == 0) paste(); refresh(); if (!on) ((android.view.inputmethod.InputMethodManager) getSystemService(INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(code.getWindowToken(), 0); }
    @Override public void onBackPressed() { if (shown) open(false); else if (!busy) super.onBackPressed(); }

    // --- test codes
    void paste() {
        final ClipData c = ((ClipboardManager) getSystemService(CLIPBOARD_SERVICE)).getPrimaryClip(); final CharSequence s = c == null || c.getItemCount() == 0 ? null : c.getItemAt(0).coerceToText(this);
        final int n = s == null ? 0 : Tests.parse(s.toString()).size(); if (n > 0) { code.setText(s); state.setText(n == 1 ? "1 prueba" : n + " pruebas"); } else state.setText("Copia un código de prueba");
    }
    void run() {
        final String s = code.getText().toString(); if (Tests.parse(s).isEmpty()) { state.setText("El código no es una prueba"); return; }
        try { t.begin(s); } catch (IOException e) { state.setText(e.toString()); return; }
        step();
    }
    boolean alive() {   // the process of the last game has not gone yet
        final java.util.List<ActivityManager.RunningAppProcessInfo> l = ((ActivityManager) getSystemService(ACTIVITY_SERVICE)).getRunningAppProcesses();
        if (l != null) for (ActivityManager.RunningAppProcessInfo i : l) if (i.processName.endsWith(":juego")) return true; return false;
    }
    int waits = 0;
    void step() {
        if (!front || !t.running()) return;
        if (alive() && waits++ < 40) { h.postDelayed(this::step, 200); return; }
        waits = 0; final String[] n = t.next();
        if (n != null) { start(n[1], t.stop().getPath()); return; }
        shown = true; refresh(); final String o = Tests.read(t.out(), 1 << 20); code.setText(o.length() > 20000 ? o.substring(0, 20000) : o); copy(); state.setText("Informe copiado, pégalo en el chat");
    }
    boolean front;
    @Override protected void onResume() { super.onResume(); front = true; refresh(); h.postDelayed(this::step, 300); }
    @Override protected void onPause() { super.onPause(); front = false; h.removeCallbacksAndMessages(null); if (busy) h.post(this::tick); }
    void copy() {
        final File f = t.out(), g = new File(root(), "generated/src/informe.txt"); String o = f.exists() && f.lastModified() + 5000 >= g.lastModified() ? Tests.read(f, 1 << 20) : t.head() + Tests.report(root(), 60);
        if (o.length() > 230000) o = o.substring(0, 230000);
        try { ((ClipboardManager) getSystemService(CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("informe", o)); say("Informe copiado"); } catch (RuntimeException e) { say("El informe es demasiado grande"); }
    }
    void start(String env, String stop) { startActivity(new Intent(this, Game.class).putExtra("dir", root().getPath()).putExtra("env", env).putExtra("stop", stop)); }

    // --- data of the game and saved game
    void menu() {
        new AlertDialog.Builder(this).setItems(new String[]{"Guardar copia de la partida", "Restaurar partida", "Cambiar datos del juego"}, (g, i) -> {
            if (i == 0) go(new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip").putExtra(Intent.EXTRA_TITLE, "TTTRecomp_partida.zip"), SAVE);
            else if (i == 1) go(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), LOAD); else pick();
        }).show();
    }
    void go(Intent i, int q) { try { startActivityForResult(i, q); } catch (ActivityNotFoundException e) { say("El celular no tiene explorador de archivos"); } }
    void pick() { go(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK); }
    @Override protected void onActivityResult(int q, int r, Intent i) {
        final Uri u = r == RESULT_OK && i != null ? i.getData() : null; if (u == null) return;
        if (q == PICK) unpack(u); else try { if (q == SAVE) store(u); else restore(u); } catch (Exception e) { say(q == SAVE ? "No se pudo guardar la copia" : "Ese archivo no es una partida"); }
    }
    static void zip(ZipOutputStream z, File f, String n) throws IOException {
        final File[] l = f.listFiles(); if (l != null) { for (File x : l) zip(z, x, n.isEmpty() ? x.getName() : n + "/" + x.getName()); return; }
        z.putNextEntry(new ZipEntry(n)); try (FileInputStream i = new FileInputStream(f)) { final byte[] b = new byte[8192]; for (int k; (k = i.read(b)) > 0; ) z.write(b, 0, k); } z.closeEntry();
    }
    void store(Uri u) throws IOException { if (!saves().isDirectory()) { say("Todavía no hay partida"); return; } try (ZipOutputStream z = new ZipOutputStream(getContentResolver().openOutputStream(u))) { zip(z, saves(), ""); } say("Copia guardada"); }
    // read whole first: a wrong file changes nothing
    void restore(Uri u) throws IOException {
        final java.util.HashMap<String, byte[]> m = new java.util.HashMap<>(); String base = null; long sum = 0;
        try (ZipInputStream z = new ZipInputStream(getContentResolver().openInputStream(u))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                final String n = e.getName().replace('\\', '/'); if (e.isDirectory()) continue; if (n.startsWith("/") || n.contains("..")) throw new IOException();
                final ByteArrayOutputStream o = new ByteArrayOutputStream(); final byte[] b = new byte[8192]; for (int k; (k = z.read(b)) > 0; ) { o.write(b, 0, k); if ((sum += k) > 32 << 20) throw new IOException(); } m.put(n, o.toByteArray());
                if (n.endsWith("/DATA.BIN")) { final String g = n.substring(0, n.length() - 9); base = g.substring(0, g.lastIndexOf('/') + 1); }
            }
        }
        if (base == null) throw new IOException();
        for (java.util.Map.Entry<String, byte[]> e : m.entrySet()) if (e.getKey().startsWith(base)) { final File f = new File(saves(), e.getKey().substring(base.length())); f.getParentFile().mkdirs(); try (FileOutputStream o = new FileOutputStream(f)) { o.write(e.getValue()); } }
        say("Partida restaurada");
    }
    void unpack(final Uri u) {
        long n = 0; try (Cursor c = getContentResolver().query(u, new String[]{OpenableColumns.SIZE}, null, null, null)) { if (c != null && c.moveToFirst()) n = c.getLong(0); } catch (Exception e) { }
        final File a = new File(root(), "assets"); if (!a.exists() && getFilesDir().getUsableSpace() < n * 3 / 2) { info.setText("Falta espacio en el celular"); return; }
        busy = true; refresh(); getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); total = Math.max(1, n); tick();
        new Thread(() -> {
            String e;
            try (ParcelFileDescriptor f = getContentResolver().openFileDescriptor(u, "r")) {
                final byte[] g = new byte[5]; if (new FileInputStream(f.getFileDescriptor()).read(g) != 5 || !new String(g, StandardCharsets.US_ASCII).equals("TTTD1")) e = "formato";
                else {
                    android.system.Os.lseek(f.getFileDescriptor(), 0, android.system.OsConstants.SEEK_SET); final File ok = new File(root(), ".listo"); ok.delete(); wipe(a); root().mkdirs(); final long s0 = SystemClock.elapsedRealtime(); e = Data.unpack(f.getFd(), root().getPath());
                    if (e.isEmpty()) { final File s = new File(root(), "generated/src"), g0 = new File(s, "graphics.cfg"); s.mkdirs(); if (!g0.exists()) text(g0, "TTT_SCALE=2\nTTT_GLRAST=1\n"); text(ok, "datos en " + (SystemClock.elapsedRealtime() - s0) / 1000 + " s\n"); }
                }
            } catch (Exception x) { e = x.toString(); }
            final String m = e; runOnUiThread(() -> { busy = false; getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); refresh(); if (!m.isEmpty()) { final String w = m.equals("formato") ? "Ese archivo no es ttt_datos.bin" : m.equals("incompleto") ? "El archivo está incompleto" : m.equals("espacio") ? "Falta espacio en el celular" : m; info.setText(w); } });
        }).start();
    }
    long total = 1;
    void tick() { if (!busy) return; bar.setProgress((int) (Data.done() * 1000 / total)); h.postDelayed(this::tick, 200); }
    static void wipe(File f) { File[] l = f.listFiles(); if (l != null) for (File x : l) wipe(x); f.delete(); }
    static void text(File f, String s) throws IOException { try (FileOutputStream o = new FileOutputStream(f)) { o.write(s.getBytes(StandardCharsets.UTF_8)); } }
}
