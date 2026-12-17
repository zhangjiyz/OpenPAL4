package org.pal4.port;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.ColorMatrixColorFilter;
import org.libsdl.app.SDLActivity;
import java.nio.ByteBuffer;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.view.MotionEvent;
import android.view.View;

import java.io.BufferedReader;
import java.io.DataInputStream;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.Arrays;

final class MapPanel extends View {
    private static final String[] NAMES = {"云天河", "韩菱纱", "柳梦璃", "慕容紫英"};
    private static final String[] SPRITES = {"set:8000 image:map", "set:gy0 image:tou1",
        "set:gy0 image:tou2", "set:gy0 image:tou4", "set:gy0 image:tou3"};
    private static final String[] TABS = {"人物", "物品", "装备", "仙术", "锻冶", "任务", "系统"};
    private static final int PAPER = 0xfffdf3d4, GOLD = 0xffe6c382, INK = 0xff163d39, RED = 0xff9d372b;
    private static final ColorMatrixColorFilter MAP_TINT = new ColorMatrixColorFilter(new float[]{
        1.1f,0,0,0,16, 0,1.12f,0,0,39, 0,0,1.05f,0,37, 0,0,0,1,0});
    private static final String[] STATS = {"精", "气", "神"};
    private static final int[] VALUES = {2, 4, 5};
    private static final int[] BARS = {0xffba4840, 0xffb58331, 0xff317984};
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF rect = new RectF();
    private final Path arrow = new Path();
    private final File assets;
    private Bitmap[] artwork = new Bitmap[5];
    private Typeface heading = Typeface.SERIF;
    private int[] party = {};
    private String title = "";
    private Bitmap map;
    int mapVersion;
    private int x = -1, y = -1;
    private float rotation, zoom = 1, panX, panY, startX, startY, lastX, lastY;
    private boolean follow, expanded, dragging;
    private float unit, dx, dy;
    private int actions;
    private boolean menu;
    private Bitmap ui;
    private final Path clip = new Path();
    private int finger = -1;
    private static final int MENU_DEVICE = 0x50414c34;
    private float touchX, touchY;

    MapPanel(Context context, File assets) {
        super(context);
        this.assets = assets;
        arrow.moveTo(0, -23);
        arrow.lineTo(17, 18);
        arrow.lineTo(0, 11);
        arrow.lineTo(-17, 18);
        arrow.close();
        setContentDescription("场景、队伍与游戏菜单");
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        // Optional decoration comes from the user's imported UI, never the APK.
        new Thread(() -> {
            Bitmap[] art = new Bitmap[5];
            Typeface face = Typeface.SERIF;
            try (BufferedReader r = Files.newBufferedReader(new File(assets, "sprites.txt").toPath())) {
                for (String line; (line = r.readLine()) != null;) {
                    int tab = line.indexOf('\t');
                    if (tab < 0) continue;
                    String path = line.substring(tab + 1);
                    if (!path.matches("sprites/[a-fA-F0-9]+[.]tga")) continue;
                    for (int i = 0; i < SPRITES.length; ++i)
                        if (line.startsWith(SPRITES[i] + "\t")) art[i] = readSprite(new File(assets, path));
                }
                face = Typeface.createFromFile(new File(assets, "fonts/pal4-hgxk.ttf"));
            } catch (IOException | RuntimeException ignored) { /* Map and stats need no extra assets. */ }
            Typeface font = face;
            post(() -> { artwork = art; heading = font; invalidate(); });
        }, "PAL4-map-art").start();
    }

    // Only the uncompressed BGRA sprites produced by the runtime UI exporter.
    private static Bitmap readSprite(File file) throws IOException {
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
        }
    }

    void update(String next, int[] members, int px, int py, float angle,
                int version, int width, int height, int[] pixels, int mask) {
        boolean changed = !title.equals(next) || (version==0) != (mapVersion==0);
        if (!changed && !menu && actions==mask && mapVersion==version && x==px && y==py &&
            rotation==angle && Arrays.equals(party,members)) return;
        if (menu) { endTouch(); ui=null; }
        menu = false;
        actions = mask;
        if (changed) expanded = false;
        if (version == 0) map = null;
        if (pixels != null) {
            if (map == null || map.getWidth()!=width || map.getHeight()!=height)
                map = Bitmap.createBitmap(width,height,Bitmap.Config.ARGB_8888);
            map.setPixels(pixels,0,width,0,0,width,height);
        }
        title = next;
        mapVersion = version;
        party = members;
        x = px;
        y = py;
        rotation = angle;
        invalidate();
    }

    void showUi(int width, int height, ByteBuffer rgba) {
        menu = true;
        expanded = false;
        if (ui == null || ui.getWidth()!=width || ui.getHeight()!=height) {
            ui = Bitmap.createBitmap(width,height,Bitmap.Config.ARGB_8888);
            ui.setHasAlpha(false);
            ui.setDensity(Bitmap.DENSITY_NONE);
        }
        ui.copyPixelsFromBuffer(rgba);
        invalidate();
    }

    private void text(Canvas c,String s,float x,float y,float size,int color,boolean brush) {
        p.setColor(color);
        p.setTypeface(brush ? heading : Typeface.DEFAULT);
        p.setTextAlign(Paint.Align.CENTER);
        p.setTextSize(size);
        c.drawText(s,x,y,p);
    }

    private void line(Canvas c,float x,float y,float r,float b,float width,int color) {
        p.setStrokeWidth(width);
        p.setColor(color);
        c.drawLine(x,y,r,b,p);
    }

    private void circle(Canvas c,float x,float y,float radius,int color,float stroke) {
        p.setColor(color);
        if (stroke>0) {
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(stroke);
        }
        c.drawCircle(x,y,radius,p);
        p.setStyle(Paint.Style.FILL);
    }

    private void gradient(Canvas c,float start,float end,int a,int b) {
        p.setColor(0xffffffff);
        p.setShader(new LinearGradient(0,start,0,end,a,b,Shader.TileMode.CLAMP));
        c.drawRect(0,Math.min(start,end),1280,Math.max(start,end),p);
        p.setShader(null);
    }

    private void backdrop(Canvas c,boolean light) {
        c.drawColor(INK);
        if (artwork[0]!=null) {
            p.setColor(0xffffffff);
            rect.set(0,0,1280,960);
            c.drawBitmap(artwork[0],null,rect,p);
        }
        if (light) {
            c.drawColor(0x99f6edcf);
            p.setShader(new RadialGradient(910,376,587,0xfffcf4da,0x00fcf4da,Shader.TileMode.CLAMP));
            c.drawRect(0,0,1280,960,p);
            p.setShader(null);
        } else c.drawColor(0x9b062724);
        gradient(c,0,light ? 175 : 126,0xff0a2e2e,0x000e2625);
        gradient(c,960,light ? 618 : 830,0xff072723,0x000c2927);
    }

    private boolean hasPlayer() {
        return map!=null && x>=0 && y>=0 && x<map.getWidth() && y<map.getHeight();
    }

    private void drawMap(Canvas c,float cx,float cy,float scale,boolean track) {
        float left = cx-(track && hasPlayer() ? x : map.getWidth()/2f)*scale;
        float top = cy-(track && hasPlayer() ? y : map.getHeight()/2f)*scale;
        rect.set(left,top,left+map.getWidth()*scale,top+map.getHeight()*scale);
        p.setColor(0xffffffff);
        p.setColorFilter(MAP_TINT);
        c.drawBitmap(map,null,rect,p);
        p.setColorFilter(null);
        if (!hasPlayer()) return;
        c.save();
        c.translate(left+x*scale,top+y*scale);
        c.rotate(rotation);
        circle(c,0,0,34,0x55362312,0);
        circle(c,0,0,34,0xadffdfa6,2);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(7);
        p.setColor(0xff603223);
        c.drawPath(arrow,p);
        p.setStyle(Paint.Style.FILL);
        p.setColor(0xffffd66b);
        c.drawPath(arrow,p);
        c.restore();
    }

    private void compass(Canvas c) {
        c.save();
        c.translate(321,395);
        circle(c,0,0,247,0xff143d3b,0);
        circle(c,0,0,250,0xff947642,3);
        circle(c,0,0,243,GOLD,2);
        circle(c,0,0,218,GOLD,2);
        for (int i=0;i<72;i++) {
            if (i%18!=0) line(c,0,-238,0,i%3==0?-224:-232,i%3==0?3:2,GOLD);
            c.rotate(5);
        }
        c.save();
        clip.reset();
        clip.addCircle(0,0,215,Path.Direction.CW);
        c.clipPath(clip);
        if (map!=null) drawMap(c,0,0,hasPlayer()?2.45f:410f/Math.max(map.getWidth(),map.getHeight()),true);
        else if (artwork[0]!=null) {
            rect.set(-324,-243,324,243);
            p.setColor(0xffffffff);
            c.drawBitmap(artwork[0],null,rect,p);
        }
        c.restore();
        if (map==null) {
            c.restore();
            return;
        }
        circle(c,0,-230,25,RED,0);
        circle(c,0,-230,25,GOLD,2);
        text(c,"北",0,-219,32,PAPER,true);
        text(c,"南",0,239,24,GOLD,true);
        text(c,"东",230,9,24,GOLD,true);
        text(c,"西",-230,9,24,GOLD,true);
        c.restore();
        pill(c,"查看全图",321,691,212);
    }

    private void pill(Canvas c,String label,float cx,float cy,float width) {
        rect.set(cx-width/2,cy-31,cx+width/2,cy+31);
        p.setColor(0xeb143b38);
        c.drawRoundRect(rect,31,31,p);
        p.setStyle(Paint.Style.STROKE);
        p.setColor(GOLD);
        p.setStrokeWidth(2);
        c.drawRoundRect(rect,31,31,p);
        p.setStyle(Paint.Style.FILL);
        text(c,label,cx,cy+13,36,PAPER,true);
    }

    private void party(Canvas c) {
        int n=party.length/7;
        if (n==0) return;
        float step=n==4?139:n==3?172:246;
        for (int i=0; i<n; i++) {
            int k=i*7,id=party[k];
            float cy=391+(i-(n-1)*.5f)*step;
            float radius=n==1?112:n==2?88:n==3?69:56;
            float cx=n==1?759:706;
            circle(c,cx,cy,radius+6,0xffae8e58,0);
            circle(c,cx,cy,radius+3,PAPER,0);
            circle(c,cx,cy,radius,0xff94b4a1,0);
            Bitmap face=artwork[id+1];
            if (face!=null) {
                c.save();
                clip.reset();
                clip.addCircle(cx,cy,radius,Path.Direction.CW);
                c.clipPath(clip);
                rect.set(cx-radius,cy-radius,cx+radius,cy+radius*1.45f);
                p.setColor(0xffffffff);
                c.drawBitmap(face,null,rect,p);
                c.restore();
            }
            float l=n==1?913:n==2?831:800;
            float top=cy-(n==1?106:n==2?75:n==3?51:41);
            text(c,NAMES[id],l+(n==1?78:64),top,n==1?54:39,INK,true);
            text(c,"Lv. "+party[k+1],1152,top-3,n==1?28:24,RED,false);
            for (int j=0;j<3;j++) {
                int value=party[k+VALUES[j]],max=j==1?100:party[k+VALUES[j]+1];
                float y=top+(j+1)*(n==1?77:n==2?51:n==3?36:31);
                float left=l+43, right=n==1?1193:1048;
                text(c,STATS[j],l+13,y,n==1?42:30,BARS[j],true);
                text(c,value+" / "+max,n==1?1112:1129,y-2,n==1?29:22,INK,false);
                float bar=y+(n==1?16:-10);
                line(c,left,bar,right,bar,9,0x372b4339);
                float ratio=Math.max(0,Math.min(1,value/(float)Math.max(1,max)));
                if (ratio>0) line(c,left,bar,left+(right-left)*ratio,bar,9,BARS[j]);
            }
        }
    }

    private void icon(Canvas c,int i,int color) {
        p.setColor(color);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(4);
        p.setStrokeJoin(Paint.Join.ROUND);
        p.setStrokeCap(Paint.Cap.ROUND);
        clip.reset();
        switch (i) {
        case 0:
            c.drawCircle(0,-12,13,p);
            clip.moveTo(-26,22); clip.cubicTo(-24,-3,24,-3,26,22);
            clip.lineTo(-26,22);
            break;
        case 1:
            clip.moveTo(-12,-13); clip.lineTo(-19,-26); clip.lineTo(0,-21);
            clip.lineTo(18,-26); clip.lineTo(11,-13);
            clip.cubicTo(48,30,4,26,0,26); clip.cubicTo(-6,26,-46,27,-12,-13);
            clip.lineTo(12,-13);
            c.drawCircle(0,8,7,p);
            break;
        case 2:
            clip.moveTo(-9,2); clip.lineTo(12,-22); clip.lineTo(26,-26);
            clip.lineTo(22,-12); clip.lineTo(-2,9);
            clip.moveTo(-17,-5); clip.lineTo(5,17);
            clip.moveTo(-5,5); clip.lineTo(-24,24);
            clip.moveTo(-26,17); clip.lineTo(-17,26);
            break;
        case 3:
            for (int j=0;j<3;j++) {
                c.save(); c.rotate((j-1)*52,0,19);
                clip.reset(); clip.moveTo(0,19); clip.quadTo(-21,0,0,-26);
                clip.quadTo(21,0,0,19); c.drawPath(clip,p); c.restore();
            }
            clip.reset(); clip.moveTo(-18,26); clip.lineTo(18,26);
            break;
        case 4:
            c.save(); c.rotate(41);
            rect.set(-26,-22,26,-4); c.drawRoundRect(rect,3,3,p);
            rect.set(-6,-4,6,29); c.drawRoundRect(rect,2,2,p);
            c.restore();
            break;
        case 5:
            rect.set(-24,-24,-13,22); c.drawRoundRect(rect,4,4,p);
            clip.moveTo(-13,-19); clip.lineTo(22,-19); clip.lineTo(22,25);
            clip.lineTo(-13,17); clip.moveTo(-4,-7); clip.lineTo(12,-7);
            clip.moveTo(-4,4); clip.lineTo(8,4);
            break;
        case 6:
            c.drawCircle(0,0,10,p);
            c.drawCircle(0,0,21,p);
            for (int j=0;j<8;j++) { c.drawLine(0,21,0,28,p); c.rotate(45); }
            break;
        }
        c.drawPath(clip,p);
        p.setStyle(Paint.Style.FILL);
        p.setStrokeCap(Paint.Cap.BUTT);
    }

    private boolean available(int action) { return (actions & (1<<(action-1)))!=0; }

    private void toolbar(Canvas c) {
        gradient(c,720,790,0x000b302f,0xff0b302f);
        p.setColor(0xff0b302f);
        c.drawRect(0,790,1280,960,p);
        line(c,0,789,1280,789,2,0x9fe5c58a);
        for (int i=0;i<7;i++) {
            boolean active=available(i+1);
            c.save();
            c.translate((i+.5f)*1280/7,821);
            circle(c,0,0,53,0xff0b302f,0);
            circle(c,0,0,47,active?GOLD:0xff547167,2);
            circle(c,0,0,40,active?0xff285651:0xff173b3a,0);
            icon(c,i,active?PAPER:0xff8a9c8b);
            text(c,TABS[i],0,102,43,active?PAPER:0xff8a9c8b,true);
            c.restore();
        }
    }

    private float fit() { return Math.min(1250f/map.getWidth(),710f/map.getHeight()); }
    private void reset(boolean track) {
        follow=track;
        zoom=track?3.4f:1;
        panX=panY=0;
    }

    private void fullMap(Canvas c) {
        c.drawColor(0xff102f30);
        c.save();
        c.clipRect(0,111,1280,840);
        drawMap(c,640+panX,475+panY,zoom*fit(),follow);
        c.restore();
        text(c,title,640,78,56,PAPER,true);
        pill(c,"返回",1148,60,165);
        pill(c,"全图",190,899,168);
        if (hasPlayer()) pill(c,"跟随",410,899,168);
        pill(c,"－",863,899,140);
        pill(c,"＋",1076,899,140);
    }

    @Override protected void onDraw(Canvas c) {
        unit=Math.min(getWidth()/1280f,getHeight()/960f);
        if (unit<=0) return;
        dx=(getWidth()-1280*unit)/2;
        dy=(getHeight()-960*unit)/2;
        c.drawColor(INK);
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
        if (expanded && map!=null) {
            fullMap(c);
        } else if (title.isEmpty() || party.length==0 && map==null) {
            backdrop(c,false);
            text(c,title.isEmpty()?"仙剑奇侠传四":title,640,495,99,PAPER,true);
            line(c,423,549,857,549,2,GOLD);
        } else {
            backdrop(c,true);
            text(c,title,640,88,69,PAPER,true);
            if (available(8)) pill(c,"帮助",1148,66,156);
            compass(c);
            party(c);
            if (available(9)) pill(c,"路标",786,690,167);
            if (available(10)) pill(c,"技能",1040,690,167);
            toolbar(c);
        }
        c.restore();
    }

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

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (unit<=0) return false;
        float px=(e.getX()-dx)/unit,py=(e.getY()-dy)/unit;
        if (menu) {
            forward(e,px,py);
            return true;
        }
        switch (e.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
            startX=lastX=px;
            startY=lastY=py;
            dragging=false;
            break;
        case MotionEvent.ACTION_MOVE:
            if (expanded && map!=null && startY>110 && startY<840 &&
                (dragging || Math.hypot(startX-px,startY-py)>10)) {
                dragging=true;
                float scale=fit()*zoom;
                if (follow && hasPlayer()) {
                    panX=(map.getWidth()*.5f-x)*scale;
                    panY=(map.getHeight()*.5f-y)*scale;
                }
                follow=false;
                float mx=map.getWidth()*scale/2,my=map.getHeight()*scale/2;
                panX=Math.max(-mx,Math.min(mx,panX+px-lastX));
                panY=Math.max(-my,Math.min(my,panY+py-lastY));
                invalidate();
            }
            lastX=px;
            lastY=py;
            break;
        case MotionEvent.ACTION_UP:
            if (dragging || Math.hypot(startX-px,startY-py)>30) return true;
            if (expanded && map!=null) {
                if (py<112 && px>1040) expanded=false;
                else if (py>840) {
                    if (Math.abs(px-190)<100) reset(false);
                    else if (Math.abs(px-410)<100 && hasPlayer()) reset(true);
                    else if (Math.abs(px-863)<91 || Math.abs(px-1076)<91) {
                        float old=zoom;
                        zoom=Math.max(1,Math.min(8,zoom*(px<960?1/1.35f:1.35f)));
                        panX*=zoom/old;
                        panY*=zoom/old;
                    }
                }
            } else if (map!=null && (Math.hypot(px-321,py-395)<255 ||
                       (Math.abs(px-321)<143 && Math.abs(py-691)<44))) {
                expanded=true;
                reset(false);
            } else {
                int action=0;
                if (py>765 && px>=0 && px<1280) action=1+(int)(px*7/1280);
                else if (px>1040 && py<115) action=8;
                else if (Math.abs(py-690)<43) {
                    if (Math.abs(px-786)<100) action=9;
                    if (Math.abs(px-1040)<100) action=10;
                }
                if (action!=0 && available(action)) SecondaryScreen.nativeAction(action);
            }
            invalidate();
            performClick();
            break;
        }
        return true;
    }

    @Override public boolean performClick() {
        super.performClick();
        return true;
    }
}
