package org.pal4.port;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Typeface;
import java.io.BufferedReader;
import java.io.DataInputStream;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;

// Read the same exported sprites as the original HUD and system menu, off the UI thread.
final class MapArtwork {
    private static final String[] TABS = {
        "zhuantai", "wupin", "zhuanbei", "juqing", "duanzao", "renwu", "duqu"
    };
    private static final String[] HUD = {
        "8000/map", "8000/zuoshangfly1", "gy0/diyuan2", "gy0/ditiao", "biaoti0/1youxia",
        "zhujiemian0/dituanniu1", "zhujiemian0/youshangkuang",
        "zhujiemian0/bangzhuanniu1", "zhujiemian0/touxianganniu1", "zhujiemian0/xue1",
        "zhujiemian0/dituanniumarker", "zhujiemian0/dituanniuxiangzi1",
        "biaoti0/1shangzhong", "biaoti0/2shang", "biaoti0/1youshang",
        "gy0/tou1bb", "gy0/tou2bb", "gy0/tou4bb", "gy0/tou3bb"
    };

    // WorldMap.rml coordinates, on its original 800 x 600 canvas.
    static final class Place {
        final String key, name;
        final int x, y, w, h;
        Place(String sprite, String name, int x, int y, int w, int h) {
            key = "zhujiemian0/" + sprite;
            this.name = name;
            this.x = x;
            this.y = y;
            this.w = w;
            this.h = h;
        }
    }

    static final Place[] PLACES = {
        new Place("bagongshan", "八公山", 579, 195, 94, 81),
        new Place("boxianzheng", "播仙镇", 142, 72, 79, 57),
        new Place("buzhoushan", "不周山", 392, 88, 89, 66),
        new Place("chaohu", "巢湖", 609, 285, 73, 48),
        new Place("fengdu", "酆都", 393, 356, 78, 55),
        new Place("fengshenling", "封神陵", 467, 115, 160, 99),
        new Place("huxianju", "狐仙居", 604, 119, 110, 68),
        new Place("jimoxian", "即墨", 666, 175, 90, 78),
        new Place("qingfengjian", "清风涧", 92, 207, 85, 56),
        new Place("qingrunfeng", "青鸾峰", 606, 391, 87, 64),
        new Place("qionghuapai", "琼华派", 147, 134, 77, 76),
        new Place("shennongdong", "神农洞", 352, 254, 68, 62),
        new Place("shouyangcheng", "寿阳城", 504, 270, 86, 65),
        new Place("taipingcun", "太平村", 674, 323, 88, 77),
        new Place("taiyixianjing", "太一仙径", 69, 100, 66, 62),
        new Place("yueyacun", "月牙村", 240, 117, 102, 64),
        new Place("yueyahegu", "月牙河谷", 258, 167, 91, 71),
        new Place("ziyunjia", "紫云架", 543, 337, 130, 83),
        new Place("chenzhou", "陈州", 460, 224, 96, 51),
        new Place("juchaoguo", "居巢国", 672, 243, 61, 48),
    };

    final Map<String, Bitmap> images = new HashMap<>();
    final Bitmap[][] tabs = new Bitmap[TABS.length][3];
    Typeface heading = Typeface.SERIF;

    final Bitmap[] movement = new Bitmap[3];
    final Bitmap[] skills = new Bitmap[4];
    private static native byte[] nativeShortcutAtlas(String path, int[] bounds);

    private void loadShortcuts(File archive) {
        skills[0] = images.get("zhujiemian0/dituanniuxiangzi1");
        int[] boxes = new int[4 * (movement.length + skills.length)];
        byte[] png = nativeShortcutAtlas(archive.getPath(), boxes);
        if (png == null) return;
        BitmapFactory.Options opts = new BitmapFactory.Options();
        opts.inJustDecodeBounds = true;
        BitmapFactory.decodeByteArray(png, 0, png.length, opts);
        if (opts.outWidth <= 0 || opts.outWidth > 2048 || opts.outHeight <= 0 || opts.outHeight > 2048) return;
        Bitmap atlas = BitmapFactory.decodeByteArray(png, 0, png.length);
        if (atlas == null) return;
        for (int i = 0; i < movement.length + skills.length; ++i) {
            int x = boxes[4*i], y = boxes[4*i+1], w = boxes[4*i+2], h = boxes[4*i+3];
            if (x < 0 || y < 0 || w <= 0 || h <= 0 ||
                x > atlas.getWidth()-w || y > atlas.getHeight()-h) continue;
            Bitmap icon = Bitmap.createBitmap(atlas, x, y, w, h);
            if (i < movement.length) movement[i] = icon;
            else skills[i - movement.length] = icon;
        }
    }

    static MapArtwork load(File gameRoot) {
        File root = new File(gameRoot, "mods/openpal4/gamedatas/ui");
        MapArtwork art = new MapArtwork();
        Map<String, String> paths = new HashMap<>();
        try (BufferedReader r = Files.newBufferedReader(new File(root, "sprites.txt").toPath())) {
            for (String line; (line = r.readLine()) != null;) {
                int tab = line.indexOf('\t');
                if (tab < 4 || !line.startsWith("set:")) continue;
                String key = line.substring(4, tab).replace(" image:", "/");
                paths.put(key, line.substring(tab + 1));
            }
        } catch (IOException ignored) { /* Fall back to text controls for missing artwork. */ }
        for (String key : HUD) art.loadSprite(root, paths, key);
        for (Place place : PLACES) {
            art.loadSprite(root, paths, place.key);
            art.loadSprite(root, paths, place.key + "1");
        }
        int[] frames = {1, 3, 4}; // normal, pressed, disabled
        for (int i = 0; i < TABS.length; i++) {
            for (int j = 0; j < frames.length; j++) {
                Bitmap b = readSprite(new File(root, "toolbar/" + TABS[i] + "-frame-" + frames[j] + ".tga"));
                if (b != null) art.tabs[i][j] = Bitmap.createScaledBitmap(b,
                    Math.max(1, b.getWidth()/2), Math.max(1, b.getHeight()/2), true);
            }
        }
        try {
            art.heading = Typeface.createFromFile(new File(root, "fonts/pal4-hgxk.ttf"));
        } catch (RuntimeException ignored) { /* Keep the system font. */ }
        art.loadShortcuts(new File(gameRoot, "gamedata/ui.cpk"));
        return art;
    }

    private void loadSprite(File root, Map<String, String> paths, String key) {
        String path = paths.get(key);
        if (path != null && path.matches("sprites/[a-fA-F0-9]+[.]tga"))
            images.put(key, readSprite(new File(root, path)));
    }

    // Only the uncompressed BGRA sprites produced by the runtime UI exporter.
    static Bitmap readSprite(File file) {
        try (DataInputStream in = new DataInputStream(Files.newInputStream(file.toPath()))) {
            byte[] header = new byte[18];
            in.readFully(header);
            int width = (header[12]&255) + ((header[13]&255)<<8);
            int height = (header[14]&255) + ((header[15]&255)<<8);
            if (header[0]!=0 || header[1]!=0 || header[2]!=2 || header[16]!=32 ||
                width<1 || height<1 || width>1024 || height>1024) return null;
            byte[] raw = new byte[width*height*4];
            in.readFully(raw);
            int[] colors = new int[width*height];
            for (int row = 0; row < height; row++) {
                int dest = (header[17]&32)!=0 ? row : height-1-row;
                for (int col = 0; col < width; col++) {
                    int i = (row*width+col)*4;
                    colors[dest*width+col] = (raw[i+3]<<24) | ((raw[i+2]&255)<<16) |
                        ((raw[i+1]&255)<<8) | (raw[i]&255);
                }
            }
            return Bitmap.createBitmap(colors, width, height, Bitmap.Config.ARGB_8888);
        } catch (IOException ignored) { return null; }
    }
}
