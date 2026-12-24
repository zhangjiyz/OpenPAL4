package org.pal4.port;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.IOException;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;

public final class OfflineInstallActivity extends Activity {
    private static final ExecutorService INSTALLER = Executors.newSingleThreadExecutor();
    private static final long MEBIBYTE = 1024 * 1024;
    private final Runnable showGame = this::launchGame;
    private Future<?> installTask;
    private ProgressBar progress;
    private TextView status;
    private Button retry;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        final LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setGravity(Gravity.CENTER_VERTICAL);
        final int padding = Math.round(32 * getResources().getDisplayMetrics().density);
        layout.setPadding(padding, padding, padding, padding);

        final TextView title = new TextView(this);
        title.setText("首次安装游戏资源");
        title.setTextSize(24);
        layout.addView(title);
        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(1000);
        layout.addView(progress, new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        status = new TextView(this);
        layout.addView(status);
        retry = new Button(this);
        retry.setText("重试");
        retry.setOnClickListener(view -> startInstall());
        layout.addView(retry);
        setContentView(layout);
        startInstall();
    }

    private void startInstall() {
        retry.setVisibility(View.GONE);
        progress.setIndeterminate(true);
        status.setText("正在检查资源和存储位置…");
        final Context context = getApplicationContext();
        final String storage = getIntent().getStringExtra("storage");
        installTask = INSTALLER.submit(() -> {
            try {
                BundledGameData.install(context, storage, new BundledGameData.Progress() {
                    private long lastUpdate;

                    @Override
                    public void update(long installed, long total) {
                        final long now = SystemClock.elapsedRealtime();
                        if (now - lastUpdate < 120 && installed != total) return;
                        lastUpdate = now;
                        runOnUiThread(() -> showProgress(installed, total));
                    }
                });
                GameDataDirectory.remember(context, storage);
                runOnUiThread(showGame);
            } catch (IOException | RuntimeException error) {
                if (Thread.currentThread().isInterrupted()) return;
                Log.e("PAL4", "Offline installation failed", error);
                runOnUiThread(() -> showFailure(error));
            }
        });
    }

    private void showProgress(long installed, long total) {
        if (isFinishing() || isDestroyed()) return;
        progress.setIndeterminate(false);
        progress.setProgress(total == 0 ? 1000 : (int) (1000.0 * installed / total));
        status.setText(String.format(Locale.ROOT, "已处理 %,d / %,d MiB", installed / MEBIBYTE, total / MEBIBYTE));
    }

    private void showFailure(Exception error) {
        if (isFinishing() || isDestroyed()) return;
        progress.setIndeterminate(false);
        final String detail = error.getLocalizedMessage();
        status.setText("资源安装失败。已完成的文件会在重试时保留。\n" +
            (detail == null ? error.getClass().getSimpleName() : detail));
        retry.setVisibility(View.VISIBLE);
    }

    private void launchGame() {
        if (isFinishing() || isDestroyed()) return;
        final Intent game = new Intent(this, VulkanActivity.class).putExtras(getIntent());
        startActivity(game);
        finish();
    }

    @Override
    protected void onDestroy() {
        if (installTask != null) installTask.cancel(true);
        super.onDestroy();
    }
}
