package com.ijue30s.tttrecomp;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;

// Test codes: "[name]" opens a run of the game, "NAME=value" its settings, "#" a note. The runs go one after another, and their reports into one.
final class Tests {
    final File root, dir; final SharedPreferences p;
    Tests(Context c, File root) { this.root = root; dir = new File(c.getFilesDir(), "pruebas"); dir.mkdirs(); p = c.getSharedPreferences("pruebas", 0); }

    static ArrayList<String[]> parse(String s) {
        final ArrayList<String[]> l = new ArrayList<>();
        for (String x : s.split("\n")) {
            x = x.trim(); if (x.isEmpty() || x.startsWith("#")) continue;
            if (x.startsWith("[") && x.endsWith("]")) { l.add(new String[]{x.substring(1, x.length() - 1).trim(), ""}); continue; }
            final int q = x.indexOf('='); if (q < 1 || !x.substring(0, q).trim().matches("TTT_[A-Z0-9_]+")) return new ArrayList<>();
            if (l.isEmpty()) l.add(new String[]{"prueba", ""});
            l.get(l.size() - 1)[1] += x.substring(0, q).trim() + "=" + x.substring(q + 1).trim() + "\n";
        }
        return l;
    }
    boolean running() { return p.getInt("at", -1) >= 0; }
    int at() { return p.getInt("at", -1); }
    ArrayList<String[]> plan() { return parse(read(new File(dir, "plan.txt"), 1 << 20)); }
    void begin(String s) throws IOException { Main.text(new File(dir, "plan.txt"), s); Main.text(out(), head()); stop().delete(); p.edit().putInt("at", 0).commit(); }
    void end() { p.edit().putInt("at", -1).commit(); }
    File out() { return new File(dir, "informe.txt"); }
    File stop() { return new File(dir, "alto"); }
    // the run that has just ended: its report, and the next one; null when there are no more
    String[] next() {
        final ArrayList<String[]> l = plan(); final int i = at();
        if (i > 0 && i <= l.size()) try (FileOutputStream o = new FileOutputStream(out(), true)) { o.write(("\n===== " + l.get(i - 1)[0] + "\n" + report(root, 60)).getBytes(StandardCharsets.UTF_8)); } catch (IOException e) { }
        if (i >= l.size() || stop().exists()) { end(); return null; }
        p.edit().putInt("at", i + 1).commit(); return l.get(i);
    }

    static String read(File f, int max) {
        try (InputStream i = new FileInputStream(f)) { final ByteArrayOutputStream o = new ByteArrayOutputStream(); final byte[] b = new byte[16384]; for (int n; o.size() < max && (n = i.read(b)) > 0; ) o.write(b, 0, n); return o.toString("UTF-8"); } catch (IOException e) { return ""; }
    }
    String head() {
        return Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + ", app " + ver() + "\n" + read(new File(root, ".listo"), 200);
    }
    static String ver() { return "0.10"; }
    private static final String[] KEEP = {"perf ", "hilo gl", "ritmo:", "es:", "gl:", "gfx", "sound:", "sonido:", "vtx: M", "hilos", "input: contexto", "rueda:", "revenge:", "gpu_res", "load:", "prof:", "save:", "input: pausa", "resolucion interna", "gpu: ajustes", "gpu: medicion"};
    static boolean keep(String s) {
        for (String k : KEEP) if (s.startsWith(k)) return true;
        return s.startsWith("arranque: ") && !s.contains("perfil") && !s.contains("categoria") || s.startsWith("benchmark") && !s.contains("  TTT_") || s.contains("error") || s.contains("FALLO") || s.contains("MOTIVO");
    }
    // the clipboard takes little: the start, the lines that matter and the end
    static String report(File root, int tail) {
        final StringBuilder o = new StringBuilder(); final java.util.ArrayDeque<String> last = new java.util.ArrayDeque<>(); int n = 0;
        try (BufferedReader r = new BufferedReader(new InputStreamReader(new FileInputStream(new File(root, "generated/src/informe.txt")), StandardCharsets.UTF_8))) {
            for (String s; (s = r.readLine()) != null; n++) {
                if (s.length() > 700) s = s.substring(0, 700);
                if ((n < 14 || keep(s)) && o.length() < 150000) o.append(s).append('\n'); else { last.add(s); if (last.size() > tail) last.poll(); }
            }
        } catch (IOException e) { o.append(e).append('\n'); }
        o.append("--- final\n"); for (String s : last) o.append(s).append('\n'); return o.toString();
    }
}
