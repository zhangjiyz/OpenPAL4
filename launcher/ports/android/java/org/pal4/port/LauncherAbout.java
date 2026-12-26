package org.pal4.port;

import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup.LayoutParams;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import static org.pal4.port.LauncherUi.*;

/** Contributor names are links, rather than long raw URLs in the credits. */
final class LauncherAbout extends LauncherSheet {
    LauncherAbout(AndroidLauncherView host) { super(host); }

    void showAbout(String version) {
        heading.setText("关于  ·  OpenPAL4");
        detail.setText(version);
        LinearLayout main = column();
        LinearLayout people = row();
        for (int i = 0; i < contributorCount(); i++) weight(people, profile(i), i == 0 ? 0 : 10);
        add(main, people, 2);

        LinearLayout invite = row();
        LinearLayout pitch = column();
        add(pitch, title("加入移植团队", 16), 0);
        add(pitch, muted(PORT_INVITE), 3);
        weight(invite, pitch, 0);
        Button join = action("复制 QQ 群号\n" + QQ, true);
        join.setOnClickListener(view -> copyGroup());
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        lp.setMarginStart(dp(12));
        invite.addView(join, lp);
        add(main, invite, 14);
        add(main, muted(TITLE + "是非官方开源项目，程序免费，不含原版游戏资源，请勿购买倒卖版本。"), 12);
        add(body, main, 0);

        LinearLayout notes = column();
        add(notes, title("特别鸣谢", 16), 2);
        TextView credits = muted(THANKS);
        credits.setLineSpacing(dp(3), 1f);
        add(notes, credits, 5);
        add(notes, title("项目与许可", 16), 16);
        add(notes, muted("OpenPAL4 采用 GPL-3.0-or-later 协议。" + LICENSE_NOTE
            + "完整清单见仓库 docs/THIRD_PARTY_NOTICES.md。"), 5);
        String commit = BuildConfig.GIT_COMMIT;
        add(notes, muted("核心版本 " + BuildConfig.CORE_VERSION + "    ·    " + BuildConfig.BUILD_DATE
                + (commit.isEmpty() ? "" : "    ·    " + commit)), 7);
        notes.setVisibility(View.GONE);
        add(body, notes, 0);

        LinearLayout repos = row();
        repos.addView(link("GitHub", GITHUB));
        LinearLayout.LayoutParams gap = new LinearLayout.LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        gap.setMarginStart(dp(8));
        repos.addView(link("Gitee", GITEE), gap);
        actions.addView(repos, 0, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        back.setText("鸣谢与许可");
        back.setOnClickListener(v -> {
            boolean showNotes = notes.getVisibility() != View.VISIBLE;
            notes.setVisibility(showNotes ? View.VISIBLE : View.GONE);
            main.setVisibility(showNotes ? View.GONE : View.VISIBLE);
            back.setText(showNotes ? "返回团队" : "鸣谢与许可");
            scroll.scrollTo(0, 0);
        });
        primary.setText("关闭");
        primary.setOnClickListener(v -> dialog.dismiss());
        open();
    }

    private LinearLayout profile(int i) {
        LinearLayout card = column();
        card.setGravity(Gravity.CENTER);
        card.setPadding(dp(13), dp(9), dp(13), dp(9));
        card.setClickable(true);
        card.setFocusable(true);
        card.setContentDescription(contributorRole(i) + "，" + contributorName(i) + "，打开哔哩哔哩个人空间");
        card.setOnClickListener(view -> openLink(contributorUrl(i)));
        Runnable tint = () -> {
            Palette p = host.palette();
            card.setBackground(host.panel(p.BACKGROUND, card.hasFocus() ? p.ACCENT : p.BORDER, card.hasFocus() ? 2 : 1));
            card.setForeground(new android.graphics.drawable.RippleDrawable(
                android.content.res.ColorStateList.valueOf((p.ACCENT & 0x00ffffff) | 0x30000000), null,
                host.panel(0xffffffff, 0xffffffff, 0)));
        };
        host.bindPalette(card, tint);
        card.setOnFocusChangeListener((v, focused) -> tint.run());
        card.addView(muted(contributorRole(i)));
        card.addView(title(contributorName(i), 18));
        card.addView(accent("B 站个人空间  ↗", 13));
        return card;
    }

    private Button link(String label, String url) {
        Button button = action(label + "  ↗", false);
        button.setOnClickListener(v -> openLink(url));
        return button;
    }

    private void openLink(String url) {
        try {
            context.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (ActivityNotFoundException | SecurityException unavailable) {
            Toast.makeText(context, "没有可打开此链接的应用", Toast.LENGTH_SHORT).show();
        }
    }

    private void copyGroup() {
        ClipboardManager clipboard = context.getSystemService(ClipboardManager.class);
        if (clipboard == null) return;
        clipboard.setPrimaryClip(ClipData.newPlainText("OpenPAL4 QQ", QQ));
        if (Build.VERSION.SDK_INT < 33)
            Toast.makeText(context, "已复制 QQ 群号：" + QQ, Toast.LENGTH_SHORT).show();
    }
}
