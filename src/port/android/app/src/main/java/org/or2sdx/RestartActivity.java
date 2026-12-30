package org.or2sdx;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;

/** Some settings need a fresh process: the game's state cannot be started twice in one. */
public class RestartActivity extends Activity {
    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        Process.killProcess(getIntent().getIntExtra("pid", 0));
        // Android has to see the old game gone first, or it hands the start to that one and nothing opens.
        new Handler(Looper.getMainLooper()).postDelayed(new Runnable() { @Override public void run() { again(); } }, 1000);
    }

    private void again() {
        startActivity(new Intent(this, GameActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            .putExtra("rumble", getIntent().getStringExtra("rumble")).putExtra("timer", getIntent().getStringExtra("timer")));
        finish();
        Runtime.getRuntime().exit(0);
    }
}
