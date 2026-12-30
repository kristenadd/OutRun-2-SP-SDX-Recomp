package org.or2sdx;

import android.app.AlertDialog;
import android.content.DialogInterface;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.WindowManager;
import java.io.File;
import org.libsdl.app.SDLActivity;

/** The game is libmain.so (src/port/build_android.py), started by SDL's activity. */
public class GameActivity extends SDLActivity {
    private static final String ELF = "test/disk0/Jennifer/Jennifer_VGA";
    private File root;             // the folder with the game's files, which also gets the saves
    private WheelMotor motor;      // the Arcade1Up cabinet's; elsewhere it does nothing
    private int feedback = 2;      // 0 off, 1 weak, 2 normal, 3 strong: Grid Start's "rumble" extra

    @Override
    protected String[] getLibraries() { return new String[] { library() }; }

    /* In a 32-bit process the game sits at the addresses it was made for. Now and
     * then Android's own program is there already: then the other build is used. */
    private static String library;
    private static String library() {
        if (library != null) return library;
        library = "main";
        if (Process.is64Bit()) return library;
        try (java.io.BufferedReader r = new java.io.BufferedReader(new java.io.FileReader("/proc/self/maps"))) {
            for (String l; (l = r.readLine()) != null;) {
                int d = l.indexOf('-'), e = l.indexOf(' ');
                long from = Long.parseLong(l.substring(0, d), 16), to = Long.parseLong(l.substring(d + 1, e), 16);
                if (from < 0x09410000L && to > 0x08040000L) library = "main_base";
            }
        } catch (java.io.IOException | RuntimeException e) { Log.w("or2", "maps: " + e); }
        Log.i("or2", "library " + library);
        return library;
    }

    @Override
    protected String[] getArguments() {
        return new String[] { root == null ? "" : root.getPath(),
            "OR2_DIFFICULTY=" + level(getIntent().getStringExtra("difficulty")),
            "OR2_FREE_PLAY=" + onOff(getIntent().getStringExtra("free_play")),
            "OR2_TIMER=" + onOff(getIntent().getStringExtra("timer")) };
    }

    // A launcher's options (README.md). Empty: as saved in the pit stop.
    private static String onOff(String s) { return s == null ? "" : s.equals("0") || s.equals("off") ? "0" : "1"; }
    private static String level(String s) {
        int i = java.util.Arrays.asList("veryeasy", "easy", "normal", "hard", "veryhard").indexOf(s);
        return i < 0 ? "" : "" + i;
    }

    private File find() {
        for (File f : getExternalFilesDirs(null)) if (f != null && new File(f, ELF).isFile()) return f;
        return new File(getFilesDir(), ELF).isFile() ? getFilesDir() : null;
    }

    @Override
    protected void onCreate(Bundle state) {
        root = find();
        super.onCreate(root == null ? null : state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        String s = getIntent().getStringExtra("rumble");
        if (s != null) feedback = s.equals("off") || s.equals("0") ? 0 : s.equals("weak") ? 1 : s.equals("strong") ? 3 : 2;
        motor = new WheelMotor(this);
        motor.minIntervalMs = 100;
        if (root == null) new AlertDialog.Builder(this).setTitle("Game files needed")
            .setMessage("Copy the folder that prepare_android.py made to\n\n" + getExternalFilesDir(null) + "\n\nso that it holds " + ELF + ".")
            .setCancelable(false)
            .setPositiveButton("Close", new DialogInterface.OnClickListener() { @Override public void onClick(DialogInterface d, int w) { finish(); } })
            .show();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (feedback != 0) Log.i("or2", "wheel motor: " + motor.open());
    }

    @Override
    protected void onPause() { motor.close(); super.onPause(); }

    // The cabinet repeats its analog wheel and pedals as buttons on this device. The
    // game reads the real values itself, so these are dropped before SDL sees them.
    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        InputDevice d = e.getDevice();
        if (d != null && "umidokey2".equals(d.getName())) return true;
        return super.dispatchKeyEvent(e);
    }
    @Override
    public boolean dispatchGenericMotionEvent(android.view.MotionEvent e) {
        InputDevice d = e.getDevice();
        if (d != null && "umidokey2".equals(d.getName())) return true;
        return super.dispatchGenericMotionEvent(e);
    }

    /* ---- called by the game, on its own thread ---- */
    public int wheelFeedback() { return feedback; }
    public void shakeWheel(float strength) { motor.setForce(strength); }
    public void restartGame() {
        // free play and difficulty are left out: they were just saved, perhaps changed, in the pit stop
        startActivity(new Intent(this, RestartActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK).putExtra("pid", Process.myPid())
            .putExtra("rumble", getIntent().getStringExtra("rumble")).putExtra("timer", getIntent().getStringExtra("timer")));
    }

    // Quitting ends the process: the game cannot start twice in one.
    @Override
    protected void onDestroy() {
        boolean quit = isFinishing();
        super.onDestroy();
        if (quit) System.exit(0);
    }
}
