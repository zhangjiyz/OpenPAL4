package org.pal4.port;

import android.graphics.Typeface;
import android.text.format.Formatter;
import android.view.KeyEvent;
import android.view.View;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.TextView;

import java.util.function.Consumer;

import static android.view.ViewGroup.LayoutParams.WRAP_CONTENT;
import static org.pal4.port.GameDataDirectory.INTERNAL;
import static org.pal4.port.GameDataDirectory.SD;
import static org.pal4.port.LauncherUi.*;

/** Selection is provisional until the player confirms the final action. */
final class ImportGuide extends LauncherSheet {
    static final class Choice {
        final String storage;
        final boolean savesOnly, steam, include;
        Choice(String storage, boolean savesOnly, boolean steam, boolean include) {
            this.storage = storage;
            this.savesOnly = savesOnly;
            this.steam = steam;
            this.include = include;
        }
    }

    private final long internalBytes, sdBytes;
    private String storage;
    private boolean savesOnly, steam, include, choosingMethod;
    private Consumer<Choice> onImport;
    private Consumer<String> onStorage;
    private Button importSaves, export;
    private LinearLayout saveActions;

    ImportGuide(AndroidLauncherView host, String selected, long internal, long sd) {
        super(host);
        storage = selected;
        internalBytes = internal;
        sdBytes = sd;
    }

    void chooseStorage(Consumer<String> onSelect) {
        onStorage = onSelect;
        storagePage();
        open();
    }

    void showImport(Consumer<Choice> accept, Consumer<String> onExport) {
        onStorage = null;
        savesOnly = false;
        steam = BuildConfig.STEAM_DATA;
        include = false;
        onImport = accept;
        importSaves = action("导入存档", false);
        importSaves.setOnClickListener(v -> openImport(true));
        export = action("导出存档", false);
        export.setOnClickListener(v -> {
            dialog.dismiss();
            onExport.accept(storage);
        });
        saveActions = row();
        saveActions.addView(title("存档", 16));
        weight(saveActions, importSaves, 16);
        weight(saveActions, export, 10);
        dialog.setOnKeyListener((window, key, event) -> {
            if ((key != KeyEvent.KEYCODE_BACK && key != KeyEvent.KEYCODE_BUTTON_B) || !choosingMethod)
                return false;
            if (event.getAction() == KeyEvent.ACTION_UP) storagePage();
            return true;
        });
        storagePage();
        open();
    }

    private void page(boolean method) {
        choosingMethod = method;
        body.removeAllViews();
        scroll.scrollTo(0, 0);
        heading.setText(onStorage != null ? "存储位置" : method ? "选择导入方式" : LauncherDataButton.TITLE);
        detail.setText(method ? GameDataDirectory.label(storage) : "");
        back.setText(method ? "上一步" : "取消");
        back.setOnClickListener(v -> {
            include = false;
            if (method) storagePage();
            else dialog.dismiss();
        });
    }

    private RadioButton option(RadioGroup group, String text, boolean enabled, boolean chosen, Runnable click) {
        RadioButton button = new RadioButton(context);
        button.setId(View.generateViewId());
        button.setText(text);
        button.setTextSize(15);
        button.setMinHeight(dp(48));
        button.setPaddingRelative(dp(5), dp(6), dp(6), dp(6));
        button.setEnabled(enabled);
        Runnable repaint = () -> {
            LauncherUi.Palette p = host.palette();
            int stroke = button.isChecked() || button.hasFocus() ? p.ACCENT : p.BORDER;
            button.setBackground(host.panel(button.isChecked() ? p.BACKGROUND : p.PANEL, stroke,
                button.hasFocus() ? 2 : 1));
            button.setTextColor(!enabled ? p.MUTED : button.isChecked() ? p.ACCENT : p.TEXT);
            button.setButtonTintList(android.content.res.ColorStateList.valueOf(!enabled ? p.BORDER :
                button.isChecked() ? p.ACCENT : p.MUTED));
        };
        host.bindPalette(button, repaint);
        button.setOnCheckedChangeListener((v, checked) -> repaint.run());
        button.setOnFocusChangeListener((v, focused) -> repaint.run());
        RadioGroup.LayoutParams lp = new RadioGroup.LayoutParams(0, WRAP_CONTENT, 1);
        if (group.getChildCount() > 0) lp.setMarginStart(dp(10));
        group.addView(button, lp);
        if (chosen) group.check(button.getId());
        button.setOnClickListener(v -> click.run());
        return button;
    }

    private RadioGroup choices(String label) {
        RadioGroup group = new RadioGroup(context);
        group.setOrientation(LinearLayout.HORIZONTAL);
        if (label == null) add(body, group, 2);
        else {
            LinearLayout line = row();
            line.addView(muted(label));
            weight(line, group, 12);
            add(body, line, body.getChildCount() == 0 ? 0 : 6);
        }
        return group;
    }

    private void volume(RadioGroup group, String location, long bytes, TextView hint) {
        String free = bytes < 0 ? "不可用" : "可用 " + Formatter.formatShortFileSize(context, bytes);
        option(group, GameDataDirectory.label(location) + "\n" + free, bytes >= 0, location.equals(storage), () -> {
            storage = location;
            updateHint(hint);
        });
    }

    private void updateHint(TextView hint) {
        long space = SD.equals(storage) ? sdBytes : internalBytes;
        primary.setEnabled(space >= 0);
        if (export != null) {
            importSaves.setEnabled(space >= 0);
            export.setEnabled(space >= 0);
        }
        if (space < 0) hint.setText("此位置不可用，请重新插入 SD 卡或选择其他位置。");
        else if (onStorage != null) hint.setText("切换后，启动游戏、下载和导入都将使用这里的文件。");
        else hint.setText("当前选择：" + GameDataDirectory.label(storage)
            + "。导入写入此位置，导出从此位置读取。");
    }

    private void storagePage() {
        include = false;
        page(false);
        TextView hint = host.label("", 15, p -> p.TEXT);
        RadioGroup group = choices(null);
        volume(group, INTERNAL, internalBytes, hint);
        volume(group, SD, sdBytes, hint);
        add(body, hint, 14);
        if (onStorage != null) {
            add(body, muted("两个位置的文件相互独立。切换不会搬移或删除原有数据。"), 6);
        } else {
            add(body, saveActions, 14);
            add(body, muted("导出为 .pal4save，保存在系统「下载」文件夹。仅包含普通存档和预览图。"), 6);
        }
        primary.setText(onStorage != null ? "使用此位置" : BuildConfig.STEAM_DATA ? "下载或导入游戏数据" : "导入游戏数据");
        updateHint(hint);
        primary.setOnClickListener(v -> {
            if (onStorage == null) openImport(false);
            else { dialog.dismiss(); onStorage.accept(storage); }
        });
    }

    private void openImport(boolean only) {
        savesOnly = only;
        steam = only || BuildConfig.STEAM_DATA;
        methodPage();
    }

    private void methodPage() {
        page(true);
        RadioGroup content = choices("导入内容");
        option(content, "游戏数据", true, !savesOnly, () -> selectContent(false));
        option(content, "仅存档", true, savesOnly, () -> selectContent(true));

        RadioGroup source = choices("获取方式");
        TextView[] steps = new TextView[3];
        CheckBox extra = host.checkBox("", include);
        extra.setOnCheckedChangeListener((v, checked) -> include = checked);
        boolean canSteam = savesOnly || BuildConfig.STEAM_DATA;
        option(source, !canSteam ? "Steam 下载（本包不可用）" : savesOnly ? "Steam 云存档" : "从 Steam 下载",
            canSteam, steam, () -> selectSource(true, steps, extra));
        option(source, "本地导入", true, !steam, () -> selectSource(false, steps, extra));
        for (int i = 0; i < steps.length; i++) {
            LinearLayout line = row();
            TextView number = accent("0" + (i + 1), 13);
            number.setTypeface(Typeface.DEFAULT_BOLD);
            line.addView(number);
            steps[i] = host.label("", 14, p -> p.TEXT);
            weight(line, steps[i], 10);
            add(body, line, i == 0 ? 8 : 2);
        }
        add(body, extra, 0);
        explain(steps, extra);
        primary.setOnClickListener(v -> {
            Choice choice = new Choice(storage, savesOnly, steam, include);
            include = false;
            dialog.dismiss();
            onImport.accept(choice);
        });
    }

    private void selectContent(boolean only) {
        if (savesOnly == only) return;
        savesOnly = only;
        if (!BuildConfig.STEAM_DATA) steam = only;
        include = false;
        methodPage();
    }

    private void selectSource(boolean useSteam, TextView[] steps, CheckBox extra) {
        if (steam != useSteam) {
            steam = useSteam;
            include = false;
            extra.setChecked(false);
        }
        explain(steps, extra);
    }

    private void explain(TextView[] steps, CheckBox extra) {
        String suffix = savesOnly ? ".pal4save" : ".pal4data";
        String target = GameDataDirectory.label(storage);
        if (steam) {
            steps[0].setText(savesOnly ? "先在电脑上确认存档已同步到 Steam 云端。" : "准备已购买《仙剑奇侠传四》的 Steam 账号。");
            steps[1].setText("点「登录 Steam」，用账号密码或扫码登录，按提示完成验证。");
            steps[2].setText(savesOnly ? "只从云端下载到" + target + "，默认跳过同编号存档；可在 Steam 下载页面设置是否覆盖。" :
                "先校验已安装数据，通过则跳过下载；缺失文件补到" + target + "。中断可续传。");
            primary.setText("登录 Steam");
        } else {
            steps[0].setText("在电脑上用 OpenPAL4 数据包制作器生成 " + suffix + " 文件。");
            steps[1].setText("将文件传到手机的「下载」目录，无需解压。");
            steps[2].setText("点「选择文件」，选中 " + suffix + " 文件，校验通过后导入" + target + "。");
            primary.setText("选择文件");
        }
        boolean steamSavesOnly = savesOnly && steam;
        if (steamSavesOnly) {
            include = false;
            extra.setChecked(false);
            extra.setVisibility(View.GONE);
        } else {
            extra.setVisibility(View.VISIBLE);
            extra.setText(savesOnly ? "覆盖同编号存档（先备份原档和预览图）" :
                steam ? "同时下载云存档，不覆盖已有存档" : "同时导入包内存档，不覆盖已有存档");
        }
    }
}
