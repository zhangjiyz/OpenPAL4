package org.pal4.port;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.ColorMatrixColorFilter;
import android.graphics.Path;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.View;
import org.libsdl.app.SDLActivity;

import java.io.File;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.function.Consumer;

final class MapPanel extends View {
    private static final String[] TABS = {"人物", "物品", "装备", "仙术", "锻冶", "任务", "系统"};
    private static final String[] FACES = {"gy0/tou1bb", "gy0/tou2bb", "gy0/tou4bb", "gy0/tou3bb"};
    private static final int[] TAB_LEFT = {16, 118, 219, 322, 423, 525, 625};
    private static final int MENU_DEVICE = 0x50414c34;
    private static final int SPEED = 11, COMPASS = 12, FLY = 13;
    private static final String[] SPEED_NAMES = {"行走", "跑步", "快跑"};
    private static final int[] SHORTCUTS = {SPEED, 9, 10};
    private static final int SHORTCUT_X = 1192, SHORTCUT_Y = 261, SHORTCUT_STEP = 163;
    private int speed;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF rect = new RectF();
    private final LinearGradient mist = new LinearGradient(0, 723, 0, 960,
        new int[]{0x00d6f7fc, 0x8be4f7ff, 0xf0dcf5fe, 0xff8fc8e7}, null, Shader.TileMode.CLAMP);
    private final File assets;
    private final Consumer<Boolean> menuVisibility;
    private MapArtwork art = new MapArtwork();
    private final ScaleGestureDetector pinch;
    private String title = "";
    private Bitmap map, actor, ui;
    private final ArrayList<Symbol> symbols = new ArrayList<>();
    int mapVersion;
    private int x = -1, y = -1, leader = -1, actions, pressed = -1;
    private float rotation, zoom = 1, panX, panY, startX, startY, lastX, lastY;
    private boolean follow = true, world, menu, dragging;
    private float unit, dx, dy;
    private int finger = -1;
    private float touchX, touchY;

    MapPanel(Context context, File assets, Consumer<Boolean> menuVisibility) {
        super(context);
        this.assets = assets;
        this.menuVisibility = menuVisibility;
        setContentDescription("场景地图与游戏菜单");
        pinch = new ScaleGestureDetector(context, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
            @Override public boolean onScale(ScaleGestureDetector d) {
                if (map == null || world || menu) return false;
                float px = (d.getFocusX() - dx) / unit, py = (d.getFocusY() - dy) / unit;
                float u = (px - panX) / zoom, v = (py - panY) / zoom;
                zoom = Math.max(fit(), Math.min(Math.max(8, cover()), zoom * d.getScaleFactor()));
                panX = px - u * zoom;
                panY = py - v * zoom;
                follow = false;
                invalidate();
                return true;
            }
        });
        pinch.setQuickScaleEnabled(false);
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        new Thread(() -> {
            MapArtwork loaded = MapArtwork.load(assets);
            post(() -> { art = loaded; invalidate(); });
        }, "PAL4-map-art").start();
    }

    private static final class Symbol {
        final int x, y;
        final Bitmap icon;
        Symbol(int x, int y, Bitmap icon) { this.x = x; this.y = y; this.icon = icon; }
    }

    private void readSymbols(int[] data) {
        symbols.clear();
        actor = null;
        for (int i = 0; i + 4 <= data.length;) {
            int w = data[i+2], h = data[i+3];
            if (w > 0 && h > 0) {
                Bitmap b = Bitmap.createBitmap(data, i+4, w, w, h, Bitmap.Config.ARGB_8888);
                if (i == 0) actor = b;
                else symbols.add(new Symbol(data[i], data[i+1], b));
            }
            i += 4 + w*h;
        }
    }

    void setBattleVisible(boolean active) {
        setVisibility(active ? INVISIBLE : VISIBLE);
        // Only a visible world map or full-screen menu covers the floating tools.
        // update() can skip an unchanged map on the first frame after battle.
        menuVisibility.accept(!active && (world || menu));
    }

    void update(String next, int nextLeader, int px, int py, float angle,
                int version, int width, int height, int[] pixels, int[] markers, int mask, int nextSpeed) {
        boolean changed = !title.equals(next) || (version == 0) != (mapVersion == 0) ||
            (map != null && (map.getWidth() != width || map.getHeight() != height));
        if (!changed && !menu && actions == mask && mapVersion == version && x == px && y == py &&
            rotation == angle && leader == nextLeader && speed == nextSpeed) return;
        if (menu) { endTouch(); ui = null; }
        menu = false;
        actions = mask;
        speed = nextSpeed;
        if (changed) {
            follow = true;
            world = false;
            pressed = -1;
        }
        menuVisibility.accept(world);
        if (version == 0) map = null;
        if (pixels != null) {
            if (map == null || map.getWidth() != width || map.getHeight() != height)
                map = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            map.setPixels(pixels, 0, width, 0, 0, width, height);
            readSymbols(markers);
        }
        title = next;
        mapVersion = version;
        leader = nextLeader;
        x = px;
        y = py;
        rotation = angle;
        invalidate();
    }

    void showUi(int width, int height, ByteBuffer rgba) {
        menuVisibility.accept(true);
        menu = true;
        world = false;
        pressed = -1;
        if (ui == null || ui.getWidth()!=width || ui.getHeight()!=height) {
            ui = Bitmap.createBitmap(width,height,Bitmap.Config.ARGB_8888);
            ui.setHasAlpha(false);
            ui.setDensity(Bitmap.DENSITY_NONE);
        }
        ui.copyPixelsFromBuffer(rgba);
        invalidate();
    }

    private void draw(Canvas c, Bitmap b, float left, float top, float w, float h) {
        rect.set(left, top, left+w, top+h);
        p.setColor(0xffffffff);
        c.drawBitmap(b, null, rect, p);
    }

    private boolean sprite(Canvas c, String key, float left, float top, float w, float h) {
        Bitmap b = art.images.get(key);
        if (b == null) return false;
        draw(c, b, left, top, w, h);
        return true;
    }

    private void text(Canvas c, String label, float cx, float cy, float size, int color, int edge) {
        p.setTypeface(art.heading);
        p.setTextAlign(Paint.Align.CENTER);
        p.setTextSize(size);
        float baseline = cy - (p.ascent() + p.descent()) / 2;
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(size * .08f);
        p.setColor(edge);
        c.drawText(label, cx, baseline, p);
        p.setStyle(Paint.Style.FILL);
        p.setColor(color);
        c.drawText(label, cx, baseline, p);
    }

    private void caption(Canvas c, String s, float cx, float cy, float size) {
        text(c, s, cx, cy, size, 0xfffff7cf, 0xff263456);
    }

    private boolean hasPlayer() {
        return map != null && x >= 0 && y >= 0 && x < map.getWidth() && y < map.getHeight();
    }

    private float fit() { return Math.min((available(SPEED) ? 1080f : 1250f)/map.getWidth(), 665f/map.getHeight()); }
    private float cover() { return Math.max(1280f/map.getWidth(), 846f/map.getHeight()); }
    private static float clamp(float pos, float min, float max) {
        return Math.max(min, Math.min(pos, max));
    }

    private void terrain(Canvas c) {
        if (map == null) {
            sprite(c, "8000/map", 0, 0, 1280, 960);
            c.drawColor(0x70264051);
            caption(c, title, 640, 421, 76);
            return;
        }
        if (follow) {
            zoom = hasPlayer() ? cover() : fit();
            panX = 640 - (hasPlayer() ? x : map.getWidth()*.5f) * zoom;
            panY = 436 - (hasPlayer() ? y : map.getHeight()*.5f) * zoom;
        }
        float w = map.getWidth()*zoom, h = map.getHeight()*zoom;
        if (!follow && available(SPEED) && w <= 1081) panX = (1120-w)/2;
        else panX = w <= 1280 ? (1280-w)/2 : clamp(panX, 1280-w, 0);
        panY = h < 846 ? 455-h/2 : clamp(panY, 846-h, 0);
        // Keep the player clear of the header and side buttons at the map boundary.
        if (follow && hasPlayer()) {
            panX = clamp(panX, 74-x*zoom, 1060-x*zoom);
            panY = clamp(panY, 170-y*zoom, 768-y*zoom);
        }
        // Let the ink landscape show through empty space on irregular maps.
        sprite(c, "8000/map", -80, -150, 1440, 1130);
        c.drawColor(0xc0e0f3f5);
        rect.set(panX,panY,panX+w,panY+h);
        wash.setColorFilter(ink);
        c.drawBitmap(map,null,rect,wash);
        wash.setColorFilter(null);
        wash.setShader(sky);
        c.drawRect(0,0,1280,232,wash);
        wash.setShader(null);
        for (Symbol mark : symbols) {
            float u = panX + mark.x * zoom, v = panY + mark.y * zoom;
            if (u >= 0 && u <= 1280 && v >= 0 && v < 842) draw(c, mark.icon, u-21, v-21, 42, 42);
        }
        if (!hasPlayer()) return;
        c.save();
        c.translate(panX + x*zoom, panY + y*zoom);
        c.rotate(rotation);
        p.setColor(0x88ffca40);
        c.drawCircle(0, 0, 32, p);
        p.setStyle(Paint.Style.STROKE);
        p.setColor(0xff75411a);
        p.setStrokeWidth(5);
        c.drawCircle(0, 0, 32, p);
        p.setColor(0xffffeb81);
        p.setStrokeWidth(2);
        c.drawCircle(0, 0, 32, p);
        p.setStyle(Paint.Style.FILL);
        if (actor != null) draw(c, actor, -22, -22, 44, 44);
        else caption(c, "▼", 0, 0, 41);
        c.restore();
    }

    private boolean available(int action) { return (actions & (1 << (action-1))) != 0; }

    private final Paint wash = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Path roundClip = new Path();
    private final ColorMatrixColorFilter ink =
        new ColorMatrixColorFilter(new float[] {
            .59f,.27f,.05f,0,15, .12f,.82f,.06f,0,33,
            .06f,.39f,.48f,0,46, 0,0,0,1,0
        });
    private final LinearGradient sky = new LinearGradient(0,0,0,232,
        new int[]{0xffedf9fa,0xe3ecf8f6,0x88e0f7f5,0x00d6eeef}, null, Shader.TileMode.CLAMP);

    private void ring(Canvas c, float x, float y, float radius, int color, float weight) {
        p.setColor(color);
        p.setStyle(weight > 0 ? Paint.Style.STROKE : Paint.Style.FILL);
        p.setStrokeWidth(weight);
        c.drawCircle(x,y,radius,p);
        p.setStyle(Paint.Style.FILL);
    }

    private void medallion(Canvas c, float x, float y, float r, boolean down) {
        ring(c,x,y+3,r+3,0x48123948,0);
        ring(c,x,y,r+2,0xff215663,0);
        ring(c,x,y,r,down ? 0xffffe0a1 : 0xffdcfffa,0);
        ring(c,x,y,r-3,down ? 0xff93542c : 0xff206572,0);
        ring(c,x,y,r-6,down ? 0xff663620 : 0xff12384a,0);
        ring(c,x,y,r-9,0x7f9ad7d8,1.3f);
    }

    private void hud(Canvas c) {
        if (map != null) {
            float size = Math.min(68, 420f / Math.max(1, title.length()));
            float extent = Math.min(220, title.length()*size*.52f)+24;
            sprite(c,"biaoti0/1shangzhong", 0,0,1280,9);
            c.save();
            c.scale(-1,1);
            sprite(c,"biaoti0/1youshang",-155,-3,156,167);
            c.restore();
            sprite(c,"biaoti0/1youshang",1084,0,196,186);
            medallion(c,77,78,56,pressed==COMPASS);
            sprite(c,"zhujiemian0/dituanniu1",38,29,78,90);
            sprite(c,"biaoti0/2shang",470-extent,73,170,7);
            sprite(c,"biaoti0/2shang",640+extent,73,170,7);
            for (int sign = -1; sign <= 1; sign += 2) {
                float x = 640+sign*extent;
                c.save(); c.rotate(45,x,76);
                p.setColor(0xff3d888d);
                c.drawRect(x-6,70,x+6,82,p);
                c.restore();
            }
            text(c,title,640,74,size,0xff153e50,0xfff0fbf4);
        }
        if (actions != 0 && leader >= 0) {
            sprite(c,"zhujiemian0/youshangkuang",1127,0,154,202);
            if (leader != 0 || !sprite(c,"zhujiemian0/touxianganniu1",1138,40,109,109))
                sprite(c,FACES[leader],1145,41,96,103);
            sprite(c,"zhujiemian0/xue1",1138,40,109,109);
        }
        if (available(8) && !sprite(c,"zhujiemian0/bangzhuanniu1",1214,6,61,58))
            caption(c,"帮助",1230,38,31);
    }

    private void shortcut(Canvas c, int action, int x, int y) {
        boolean down = pressed == action && !dragging;
        Bitmap icon = action == SPEED ? art.movement[speed] : art.images.get(action == 9
            ? "zhujiemian0/dituanniumarker" : "zhujiemian0/dituanniuxiangzi1");
        String label = action == SPEED ? SPEED_NAMES[speed] : action == 9 ? "路标" : "技能";
        medallion(c,x,y,47,down);
        if (icon != null) {
            c.save();
            roundClip.rewind();
            roundClip.addCircle(x,y,36,Path.Direction.CW);
            c.clipPath(roundClip);
            float side = action == 10 ? 85 : action == 9 ? 68 : 72;
            draw(c,icon,x-side/2,y-side/2,side,side);
            c.restore();
        }
        p.setColor(0xff70b4b1);
        c.drawRoundRect(x-48,y+31,x+48,y+75,19,19,p);
        p.setColor(0xff133749);
        c.drawRoundRect(x-46,y+33,x+46,y+73,18,18,p);
        caption(c,label,x,y+52,30);
    }

    private void shortcuts(Canvas c) {
        int y = SHORTCUT_Y;
        for (int action : SHORTCUTS) {
            if (!available(action)) continue;
            if (y != SHORTCUT_Y) {
                p.setColor(0xff478588);
                p.setStrokeWidth(4);
                c.drawLine(SHORTCUT_X,y-90,SHORTCUT_X,y-47,p);
                ring(c,SHORTCUT_X,y-68,7,0xff649798,0);
            }
            shortcut(c,action,SHORTCUT_X,y);
            y += SHORTCUT_STEP;
        }
    }

    private void toolbar(Canvas c) {
        p.setColor(0xffffffff);
        p.setShader(mist);
        c.drawRect(0, 723, 1280, 960, p);
        p.setShader(null);
        sprite(c, "gy0/diyuan2", 0, 875, 51, 84);
        sprite(c, "gy0/ditiao", 0, 931, 1172, 29);
        // Match sysToolBar.rml's 97 x 76 slots and transparent 16px sprite padding.
        for (int i = 0; i < TABS.length; i++) {
            boolean active = available(i+1);
            Bitmap icon = art.tabs[i][!active ? 2 : pressed == i+1 ? 1 : 0];
            float padX = 16f * 97 / (i == 0 ? 99 : i == 4 ? 106 : 97);
            float padY = 16f * 76 / (i == 3 || i == 6 ? 71 : 76);
            if (icon != null)
                draw(c, icon, (TAB_LEFT[i]-padX)*1.6f, (524-padY)*1.6f, (97+2*padX)*1.6f, (76+2*padY)*1.6f);
            else text(c, TABS[i], (TAB_LEFT[i]+48)*1.6f, 900, 42,
                active ? 0xff19365b : 0xff8a9199, 0xffe6f4ff);
        }
        sprite(c, "biaoti0/1youxia", 1140, 787, 145, 176);
        if (!sprite(c, "8000/zuoshangfly1", 1173, pressed == FLY ? 851 : 843, 106, 106))
            caption(c, "御剑", 1220, 898, 36);
    }

    private void worldMap(Canvas c) {
        sprite(c, "8000/map", 0, 0, 1280, 960);
        caption(c, "天下舆图", 640, 50, 56);
        c.save();
        c.scale(1.6f, 1.6f);
        MapArtwork.Place current = null;
        for (MapArtwork.Place loc : MapArtwork.PLACES) {
            boolean here = title.contains(loc.name);
            if (here) current = loc;
            if (!here || !sprite(c, loc.key+"1", loc.x, loc.y, loc.w, loc.h))
                sprite(c, loc.key, loc.x, loc.y, loc.w, loc.h);
        }
        for (MapArtwork.Place loc : MapArtwork.PLACES) {
            boolean here = loc == current;
            text(c, loc.name, loc.x+loc.w*.5f, loc.y+loc.h-2, here ? 25 : 18,
                here ? 0xff791c09 : 0xff2e2032, 0xfffff5cd);
        }
        if (current != null) {
            float cx = current.x + current.w*.5f;
            float left = current.y < 115 ? cx + 23 : cx - 33;
            sprite(c, "8000/zuoshangfly1", left, Math.max(59, current.y-56), 66, 66);
        }
        c.restore();
        if (!sprite(c, "zhujiemian0/dituanniu1", 1179, 848, 88, 101))
            caption(c, "返回", 1212, 897, 40);
    }

    @Override protected void onDraw(Canvas c) {
        unit=Math.min(getWidth()/1280f,getHeight()/960f);
        if (unit<=0) return;
        dx=(getWidth()-1280*unit)/2;
        dy=(getHeight()-960*unit)/2;
        c.drawColor(0xff162a3d);
        if (menu) {
            // Bypass the dashboard transform and bitmap filtering at native size.
            int width=ui.getWidth(),height=ui.getHeight();
            if (Math.min(getWidth()/4,getHeight()/3)==width/4) {
                dx=(getWidth()-width)/2;
                dy=(getHeight()-height)/2;
                unit=width/1280f;
                c.drawBitmap(ui,dx,dy,null);
            } else {
                // Smaller primary surface or a frame in flight during a resize.
                rect.set(dx,dy,dx+1280*unit,dy+960*unit);
                p.setColor(0xffffffff);
                c.drawBitmap(ui,null,rect,p);
            }
            return;
        }
        c.save();
        c.translate(dx,dy);
        c.scale(unit,unit);
        if (idle()) {
            sprite(c, "8000/map", 0, 0, 1280, 960);
            c.drawColor(0x950b2335);
            caption(c, title.isEmpty() ? "仙剑奇侠传四" : title, 640, 480, 99);
        } else if (world) {
            worldMap(c);
        } else {
            terrain(c);
            hud(c);
            toolbar(c);
            shortcuts(c);
        }
        c.restore();
    }

    private boolean idle() { return title.isEmpty() || (leader < 0 && map == null); }

    private void endTouch() {
        if (finger>=0)
            SDLActivity.onNativeTouch(MENU_DEVICE,finger,MotionEvent.ACTION_UP,touchX,touchY,0);
        finger=-1;
    }

    @Override protected void onDetachedFromWindow() {
        endTouch();
        super.onDetachedFromWindow();
    }

    // SDL expects fractions of the original game view, within the 4:3 canvas.
    private void forward(MotionEvent e,float px,float py) {
        int action=e.getActionMasked();
        if (action==MotionEvent.ACTION_DOWN) {
            if (px<0 || px>=1280 || py<0 || py>=960) return;
            finger=e.getPointerId(0);
        }
        if (finger<0) return;
        if (action==MotionEvent.ACTION_UP || action==MotionEvent.ACTION_CANCEL ||
            (action==MotionEvent.ACTION_POINTER_UP && e.getPointerId(e.getActionIndex())==finger)) {
            endTouch();
        } else if (action==MotionEvent.ACTION_DOWN || action==MotionEvent.ACTION_MOVE) {
            touchX=Math.max(0,Math.min(1,px/1280f));
            touchY=Math.max(0,Math.min(1,py/960f));
            SDLActivity.onNativeTouch(MENU_DEVICE,finger,action,touchX,touchY,1);
        }
    }

    private int hit(float px, float py) {
        if (px < 0 || px >= 1280 || py < 0 || py >= 960 || idle()) return -1;
        if (px >= 1160 && py >= 825) return FLY;
        if (world) return -1;
        if (py >= 825) {
            for (int i = 0; i < TABS.length; i++)
                if (px < (TAB_LEFT[i]+99)*1.6f) return i+1;
            return 7;
        }
        if (map != null && ((py < 150 && px < 150) || (py < 122 && Math.abs(px-640) < 225))) return COMPASS;
        if (px > 1200 && py < 72) return 8;
        if (actions != 0 && leader >= 0 && px > 1127 && py < 170) return 1;
        int y = SHORTCUT_Y;
        for (int action : SHORTCUTS) {
            if (!available(action)) continue;
            if (Math.abs(px-SHORTCUT_X) <= 76 && py >= y-68 && py <= y+87) return action;
            y += SHORTCUT_STEP;
        }
        return 0;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (unit <= 0) return false;
        float px = (e.getX()-dx)/unit, py = (e.getY()-dy)/unit;
        if (menu) {
            forward(e, px, py);
            return true;
        }
        if (!world && map != null) pinch.onTouchEvent(e);
        switch (e.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
            startX = lastX = px;
            startY = lastY = py;
            dragging = false;
            pressed = hit(px, py);
            break;
        case MotionEvent.ACTION_POINTER_DOWN:
            pressed = -1;
            break;
        case MotionEvent.ACTION_MOVE:
            if (Math.hypot(startX-px, startY-py) > 24) dragging = true;
            if (dragging && pressed == 0 && map != null && !world) {
                follow = false;
                panX += px-lastX;
                panY += py-lastY;
            }
            lastX = px;
            lastY = py;
            break;
        case MotionEvent.ACTION_UP:
            int action = pressed;
            pressed = -1;
            if (action > 0 && !dragging && action == hit(px, py)) {
                if (action == FLY) {
                    world = !world;
                    menuVisibility.accept(world);
                } else if (action == COMPASS) {
                    follow = !follow;
                    if (!follow) zoom = fit();
                } else if (available(action)) {
                    SecondaryScreen.nativeAction(action);
                }
                performClick();
            }
            break;
        case MotionEvent.ACTION_CANCEL:
            pressed = -1;
            break;
        }
        invalidate();
        return true;
    }

    @Override public boolean performClick() {
        super.performClick();
        return true;
    }
}
