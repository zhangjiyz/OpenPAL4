package org.pal4.port;

import android.content.Context;
import android.graphics.*;
import android.view.MotionEvent;
import android.view.View;
import java.io.File;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

// Drawing and touch share a minimum 1200 x 900 canvas. Only local browsing
// lives here. The SDL thread owns availability, selection, costs and execution.
final class BattlePanel extends View {
    private static final int WAIT=0, COMMAND=1, MAGIC=2, STUNT=3, ITEM=4, TARGET=5;
    private static final int ACTION=1, POINTER=2, SCROLL=3, SELECT=4, SWAP=5, BACK=6, HIGHLIGHT=7, PRESS=8, CANCEL=9;
    private static final float COMMAND_SCALE=.90f;
    private static final int GOLD=0xffffeb9c, WHITE=0xffe7fbff, INK=0xff132e4a;
    private static final String[] NAMES={"云天河","韩菱纱","柳梦璃","慕容紫英"};
    private static final String[] LABELS={"攻击","仙术","特技","物品","防御","逃跑","换人"};
    private static final String[] BARS={"gy0/hong","gy0/lan","gy0/huang"};
    private static final String[] STATS={"精","气","神"};
    private static native void nativeTap(int ticket,int kind,int value,int actor);

    static final class Actor {
        final int token,role,hp,maxHp,rage,mp,maxMp,progress;
        final boolean reserve,eligible,canSwap,dead;
        final String icon,name,detail,shortInfo;
        Actor(int[] v,int n,String id,String desc) {
            token=v[n]; role=v[n+1]; hp=v[n+2]; maxHp=v[n+3]; rage=v[n+4];
            mp=v[n+5]; maxMp=v[n+6]; progress=v[n+7];
            reserve=v[n+8]!=0; eligible=v[n+9]!=0; canSwap=v[n+10]!=0; dead=v[n+11]!=0;
            if(role>=0 && role<4) {
                name=NAMES[role]; icon=BattleArt.ICONS[role];
                shortInfo="精 "+hp; detail=shortInfo+" / "+maxHp;
            } else {
                icon=id.toLowerCase(Locale.ROOT);
                // MA_DESC is the original localized name / level + race / element tooltip.
                String[] parts=desc.trim().split("\\s+");
                name=parts[0].isEmpty()?"敌方":parts[0];
                String level=parts.length>1?parts[1].replace("级",""):"？";
                String race=parts.length>2?parts[2]:"？";
                String element=parts.length>3?parts[3].replace("属性",""):"？";
                shortInfo=level+"级 · "+race+" · "+element;
                detail="等级 "+level+"　种族 "+race+"　属性 "+element;
            }
        }
    }

    // Mirrors DeliverBattle. A new ticket invalidates touches held across turns.
    static final class Frame {
        final String area;
        final int ticket,mode,active,target,selected,tab,width,height;
        final ArrayList<Actor> party=new ArrayList<>(), foes=new ArrayList<>(), targets=new ArrayList<>();
        Actor reserve,current;
        Frame(int[] v,String[] labels) {
            area=labels[0]; ticket=v[0]; mode=v[1]; active=v[2]; target=v[3];
            selected=v[4]; tab=v[6]; width=v[8]; height=v[9];
            int n=10,k=1;
            for(int j=0;j<v[7];j++,n+=12,k+=2) {
                Actor a=new Actor(v,n,labels[k],labels[k+1]);
                if(a.role<0) { if(!a.dead || a.eligible)foes.add(a); }
                else if(a.reserve)reserve=a;
                else party.add(a);
                if(a.eligible)targets.add(a);
                if(a.token==active)current=a;
            }
        }
        int focus() {
            if(mode!=TARGET)return selected;
            for(int j=0;j<targets.size();j++)if(targets.get(j).token==target)return j;
            return 0;
        }
    }

    // Original CombatRoleState uses black RGB at full opacity for state 3.
    private final ColorFilter deadPortrait=new PorterDuffColorFilter(Color.BLACK,PorterDuff.Mode.SRC_IN);
    private final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
    private final Path circle=new Path();
    private final RectF rect=new RectF();
    private final File root;
    private final ExecutorService worker=Executors.newSingleThreadExecutor();
    private final LinearGradient footer=new LinearGradient(0,773,0,900,new int[]{0x00001223,0xd406233b,0xf5031932},null,Shader.TileMode.CLAMP);
    private final LinearGradient edge=new LinearGradient(0,0,500,0,new int[]{0x80062037,0x51021922,0x000d2754},null,Shader.TileMode.CLAMP);
    private final LinearGradient top=new LinearGradient(0,0,0,154,0x88001329,0x0008262a,Shader.TileMode.CLAMP);
    private Frame f;
    private BattleArt art;
    private String area="";
    private Bitmap bg,window;
    private final RectF modal=new RectF(), commands=new RectF();
    private boolean pressing;
    private int foe,first;
    private float scale,extraX,extraY,xDown,yDown;
    private int touchTicket,touchTab;
    private final ArrayList<Hit> hits=new ArrayList<>();
    private static final class Hit {
        final RectF bounds;
        final Runnable run;
        Hit(RectF b,Runnable r){bounds=b;run=r;}
    }

    BattlePanel(Context context,File game) {
        super(context);
        root=game;
        setVisibility(GONE);
        setContentDescription("战斗指令与行动顺序");
        worker.execute(()->{
            BattleArt loaded=new BattleArt(root);
            post(()->{art=loaded;invalidate();});
        });
    }

    @Override protected void onDetachedFromWindow(){
        worker.shutdownNow();
        super.onDetachedFromWindow();
    }

    void clear(){
        if(f==null)return;
        setVisibility(GONE);
        f=null;window=null;modal.setEmpty();commands.setEmpty();pressing=false;
        hits.clear();
        foe=0;
    }

    void update(Frame next,ByteBuffer pixels) {
        modal.setEmpty();
        if(pixels!=null){
            boolean resize=window==null || window.getWidth()!=next.width || window.getHeight()!=next.height;
            if(resize)window=Bitmap.createBitmap(next.width,next.height,Bitmap.Config.ARGB_8888);
            // The disabled panel is constant while the turn gauge advances.
            if(resize || next.mode!=WAIT || f==null || f.ticket!=next.ticket)
                window.copyPixelsFromBuffer(pixels);
        }else window=null;
        if(f==null || f.ticket!=next.ticket || f.tab!=next.tab) {
            first=0;
            commands.setEmpty();
            pressing=false;
            hits.clear();
        }
        if(!next.area.equals(area)){
            area=next.area;
            bg=null;
            String name=area;
            worker.execute(()->{
                Bitmap map=BattleArt.terrain(root,name);
                post(()->{if(name.equals(area)){bg=map;invalidate();}});
            });
        }
        f=next;
        int n=f.targets.size();
        if(f.mode==TARGET && n>0)first=Math.max(0,Math.min(n-3,3*(Math.max(0,f.focus())/3)));
        if(foe>=f.foes.size())foe=0;
        setVisibility(VISIBLE);
        invalidate();
    }

    private void hit(float x,float y,float w,float h,Runnable fn) {
        hits.add(new Hit(new RectF(x,y,x+w,y+h),fn));
    }
    private void send(int kind,int index,int actor) {
        nativeTap(f.ticket,kind,index,actor);
    }
    private void commandPoint(int kind,float x,float y) {
        send(kind,(int)((x-commands.left)*10000/commands.width()),
            (int)((y-commands.top)*10000/commands.height()));
    }
    @Override protected void onSizeChanged(int w,int h,int oldW,int oldH){
        super.onSizeChanged(w,h,oldW,oldH);
        if(pressing && f!=null)send(CANCEL,0,0);
        pressing=false;
        touchTicket=-1;
        hits.clear();
        modal.setEmpty();
        commands.setEmpty();
        scale=Math.min(w/1200f,h/900f);
        if(scale<=0)return;
        extraX=Math.max(0,w/scale-1200);
        extraY=Math.max(0,h/scale-900);
    }

    @Override public boolean onTouchEvent(MotionEvent e){
        if(f==null || scale<=0)return false;
        float x=e.getX()/scale,y=e.getY()/scale;
        switch(e.getActionMasked()){
        case MotionEvent.ACTION_DOWN:
            xDown=x; yDown=y; touchTicket=f.ticket; touchTab=f.tab;
            pressing=f.mode==COMMAND && commands.contains(x,y);
            if(pressing)commandPoint(PRESS,x,y);
            break;
        case MotionEvent.ACTION_POINTER_DOWN:
        case MotionEvent.ACTION_CANCEL:
            if(pressing)send(CANCEL,0,0);
            pressing=false;touchTicket=-1;break;
        case MotionEvent.ACTION_UP:
            if(f.ticket!=touchTicket || f.tab!=touchTab)break;
            if(pressing){
                pressing=false;
                if(commands.contains(x,y) && Math.hypot(x-xDown,y-yDown)<90)commandPoint(ACTION,x,y);
                else send(CANCEL,0,0);
                break;
            }
            if(Math.abs(y-yDown)>65 && xDown>450+extraX/2 && f.mode>=MAGIC){
                int pos=Math.max(0,f.focus()+(y<yDown?3:-3));
                if(f.mode==TARGET){
                    // Move the highlight without confirming an action.
                    if(!f.targets.isEmpty())send(HIGHLIGHT,0,f.targets.get(Math.min(pos,f.targets.size()-1)).token);
                }else if(modal.contains(xDown,yDown))send(SCROLL,y<yDown?5:-5,0);
                break;
            }
            if(modal.contains(xDown,yDown) && modal.contains(x,y)){
                send(POINTER,(int)((x-modal.left)*10000/modal.width()),(int)((y-modal.top)*10000/modal.height()));
                break;
            }
            for(int i=hits.size()-1;i>=0;i--){
                Hit h=hits.get(i);
                if(h.bounds.contains(xDown,yDown) && h.bounds.contains(x,y)){
                    h.run.run();invalidate();break;
                }
            }
            break;
        }
        return true;
    }

    private void gradient(Canvas c,Shader shader,float x,float y,float r,float b){
        p.setShader(shader); c.drawRect(x,y,r,b,p); p.setShader(null);
    }
    private void image(Canvas c,Bitmap b,float x,float y,float w,float h){
        if(b==null)return;
        rect.set(x,y,x+w,y+h);
        c.drawBitmap(b,null,rect,p);
    }
    private void art(Canvas c,String name,float x,float y,float w,float h){
        image(c,art.get(name),x,y,w,h);
    }
    private void text(Canvas c,String s,float x,float y,float size,int color,float width,int stroke) {
        if(s.isEmpty())return;
        p.setTextAlign(Paint.Align.CENTER); p.setTextSize(size); p.setTextScaleX(1);
        p.setTextScaleX(Math.min(1,width/Math.max(1,p.measureText(s))));
        float base=y-(p.ascent()+p.descent())*.5f;
        if(stroke!=0){
            p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(size*.075f);p.setStrokeJoin(Paint.Join.ROUND);
            p.setColor(stroke);c.drawText(s,x,base,p);p.setStyle(Paint.Style.FILL);
        }
        p.setColor(color);c.drawText(s,x,base,p);p.setTextScaleX(1);p.setColor(Color.WHITE);
    }

    private void figures(Canvas c,int value,int right,int y) {
        String s=Integer.toString(Math.max(0,value));
        if(art.get("0")==null){text(c,s,right-29,y+7,16,GOLD,60,INK);return;}
        for(int i=s.length()-1;i>=0;i--){
            Bitmap digit=art.get(s.substring(i,i+1));
            if(digit!=null){right-=digit.getWidth();image(c,digit,right,y,digit.getWidth(),15);}
        }
    }
    private void card(Canvas c,Actor a,int slot) {
        boolean four=f.party.size()>3;
        float s=four?1.24f:1.68f;
        float x=(four?92:56)+extraX/4;
        float y=(four?114:99)+slot*(four?164:218)+(slot+.5f)*extraY/(four?4:3);
        boolean swap=f.mode==COMMAND && a.canSwap && f.reserve!=null;
        if(f.mode==TARGET && a.eligible) {
            hit(x-14,y+12,222*s,124*s,()->send(SELECT,0,a.token));
            if(f.target==a.token) {
                p.setColor(0x66ffd95d);c.drawRoundRect(x-14,y+12,x+210*s,y+136*s,18,18,p);
                p.setColor(Color.WHITE);
            }
        }
        if(a.token==f.active && f.mode!=WAIT) {
            art(c,"gy0/sanjiaob",x-44,y+47*s,39,46);
            float cx=x+53*s,cy=y+67*s,r=113*s;
            gradient(c,new RadialGradient(cx,cy,r,0x88ffda73,0x00ffda73,Shader.TileMode.CLAMP),
                (int)(cx-r),(int)(cy-r),(int)(cx+r),(int)(cy+r));
        }
        c.save(); c.translate(x,y); c.scale(s,s);
        art(c,"battle-text-touxiangkuang",23,31,182,108);
        for(int i=0;i<3;i++){
            int v=i==0?a.hp:i==1?a.rage:a.mp, max=i==0?a.maxHp:i==1?100:a.maxMp;
            float w=72*Math.max(0,Math.min(1,(float)v/Math.max(1,max)));
            if(w>0)art(c,BARS[i],130,46+23*i,w,4);
            text(c,STATS[i],122,42+23*i,16,0xff111820,19,0xffffffe6);
            figures(c,v,195,30+23*i);
        }
        if(a.dead)p.setColorFilter(deadPortrait);
        art(c,"role"+a.role,0,7,119,138);
        p.setColorFilter(null);
        art(c,"gy0/mingzikuang",3,17,21,86);
        if(art.get("name"+a.role)!=null)art(c,"name"+a.role,5,31,17,57);
        else for(int i=0;i<a.name.length();i++)text(c,a.name.substring(i,i+1),14,33+16*i,15,WHITE,17,INK);
        if(swap) {
            art(c,"battle-text-hkb",127,95,44,20);
            text(c,"换人",149,105,16,INK,42,Color.WHITE);
            hit(x+170,y+125,165,104,()->send(SWAP,0,a.token));
        }
        art(c,"gy0/zhangdouditiao",-6/s,125,217,19);
        c.restore();
    }

    private void line(Canvas c,Actor a,int index) {
        if(a.dead)return;
        float left=173+(885+extraX)*a.progress/6400f;
        Bitmap img=art.get("head/"+a.icon);
        if(img!=null)image(c,img,left,10,128,128);
        else text(c,a.name.substring(0,1),left+64,a.role<0?104:30,38,GOLD,58,INK);
        if(index>=0) hit(left+8,62,112,81,()->{
            foe=index;
            if(f.mode==TARGET && a.eligible)send(HIGHLIGHT,0,a.token);
        });
    }

    private void wheel(Canvas c) {
        if(window==null)return;
        // The game renders all six faces, rims, labels and input states together.
        float w=622*COMMAND_SCALE,h=w*window.getHeight()/window.getWidth();
        commands.set(827-w/2,476-h/2,827+w/2,476+h/2);
        commands.offset(extraX/2,extraY/2);
        c.drawBitmap(window,null,commands,p);
    }

    private void targetBadge(Canvas c) {
        if(window==null)return;
        c.save();
        circle.rewind();
        circle.addCircle(521.5f,216.5f,74.5f,Path.Direction.CW);
        c.clipPath(circle);
        image(c,window,446,141,151,151);
        c.restore();
    }

    private void footer(Canvas c) {
        c.save(); c.translate(0,extraY);
        gradient(c,footer,0,773,1200+extraX,900);
        p.setColor(0xc9a7eced);c.drawRect(5,799,1195+extraX,801,p);p.setColor(Color.WHITE);
        boolean main=f.mode<=COMMAND;
        int which=f.mode>=MAGIC && f.mode<=ITEM?f.mode-1:f.selected;
        String label=f.mode==WAIT?"待机":which>=0&&which<7?LABELS[which]:"选定";
        text(c,label,110,850,54,GOLD,187,INK);
        text(c,"◇",215,850,28,0xff96ebe9,30,INK);
        if(main && !f.foes.isEmpty()) {
            Actor enemy=f.foes.get(foe);
            if(f.foes.size()>1){
                art(c,"gy0/sanjiao",246,819,51,59);
                art(c,"gy0/sanjiaob",1108+extraX,819,51,59);
                hit(222,799+extraY,100,101,()->foe=(foe+f.foes.size()-1)%f.foes.size());
                hit(1082+extraX,799+extraY,118,101,()->foe=(foe+1)%f.foes.size());
            }
            art(c,"head/"+enemy.icon,299,755,119,119);
            text(c,enemy.name,482,850,49,GOLD,179,INK);
            text(c,enemy.detail,830+extraX/2,850,40,WHITE,500+extraX,INK);
        }else if(!main){
            String hint=f.current==null?"":f.current.name+"　";
            if(f.mode==MAGIC && f.current!=null)hint+="神 "+f.current.mp+" / "+f.current.maxMp;
            if(f.mode==STUNT && f.current!=null)hint+="气 "+f.current.rage+" / 100";
            if(f.mode==ITEM)hint+="选择物品";
            if(f.mode==TARGET)hint+="选择目标";
            text(c,hint,580+extraX/2,850,43,WHITE,636+extraX,INK);
            art(c,"duihuakuang0/bottonskill",946+extraX,811,222,79);
            text(c,"返回",1057+extraX,850,44,INK,200,0);
            hit(920+extraX,799+extraY,280,101,()->send(BACK,0,0));
        }
        c.restore();
    }

    private void detail(Canvas c,String desc) {
        String s=desc.replace('\n',' ').replace('\r',' ').trim();
        float sz=s.length()<=15?37:s.length()<34?33:28;
        p.setTextSize(sz);
        int start=0;
        ArrayList<String> lines=new ArrayList<>();
        while(start<s.length() && lines.size()<3) {
            int count=p.breakText(s,start,s.length(),true,551,null);
            if(count<=0)break;
            String line=s.substring(start,start+count);
            start+=count;
            if(lines.size()==2 && start<s.length())line=line.substring(0,line.length()-1)+"…";
            lines.add(line);
        }
        for(int i=0;i<lines.size();i++)
            text(c,lines.get(i),839,686+(i-(lines.size()-1)*.5f)*(sz+7),sz,INK,551,0);
    }

    private void selector(Canvas c) {
        if(window==null)return;
        // The entire WinSelect window is rendered by the game's RmlUi controls.
        // Keep its aspect ratio and use this same rectangle for inverse hit testing.
        float ratio=Math.min(676f/window.getWidth(),600f/window.getHeight());
        float w=window.getWidth()*ratio,h=window.getHeight()*ratio;
        modal.set(827-w/2,466-h/2,827+w/2,466+h/2);
        modal.offset(extraX/2,extraY/2);
        c.drawBitmap(window,null,modal,p);
    }

    private void targets(Canvas c) {
        int count=f.targets.size();
        String title=count>0 && f.targets.get(0).role>=0?"选择队友":"选择敌人";
        text(c,title,847,234,42,INK,438,0);
        if(count==0){text(c,"暂无可用选项",836,428,45,INK,505,0);return;}
        int top=count>=3?272:count==2?320:366,height=count>3?94:count==3?107:126;
        for(int i=first;i<Math.min(first+3,count);i++){
            int y=top+(i-first)*height;
            boolean selected=f.focus()==i;
            if(selected){
                p.setColor(0xaaffdf87);c.drawRoundRect(555,y,1121,y+height,10,10,p);
            }
            p.setColor(0x70276390);c.drawRect(555,y+height-2,1121,y+height,p);p.setColor(Color.WHITE);
            Actor a=f.targets.get(i);
            art(c,"head/"+a.icon,540,y+height/2f-(a.role<0?84:22),111,111);
            hit(extraX/2+827+(555-827)*COMMAND_SCALE,extraY/2+466+(y-466)*COMMAND_SCALE,
                566*COMMAND_SCALE,height*COMMAND_SCALE,()->send(SELECT,0,a.token));
            int color=selected?0xff542b0f:INK;
            text(c,a.name,739,y+height/2f,41,color,189,0);
            text(c,a.shortInfo,973,y+height/2f,32,color,263,0);
            if(selected)detail(c,a.detail);
        }
        if(count>3){
            text(c,(first+1)+"–"+(first+3)+" / "+count+"　上下滑动",837,590,25,INK,545,0);
        }
    }

    @Override protected void onDraw(Canvas c) {
        hits.clear();
        if(f==null)return;
        c.drawColor(0xff183853);
        if(art==null || scale<=0)return;
        c.save();c.scale(scale,scale);
        p.setTypeface(art.face);
        p.setColor(Color.WHITE);
        float fill=Math.max(1+extraX/1200,1+extraY/900);
        image(c,bg,600+extraX/2-600*fill,450+extraY/2-450*fill,1200*fill,900*fill);
        c.drawColor(0x52061831);
        gradient(c,edge,0,0,500,900+extraY);
        gradient(c,top,0,0,1200+extraX,154);
        art(c,"duihuakuang0/guai",19,34,61,70);
        art(c,"duihuakuang0/x",84,67,31,29);
        text(c,Integer.toString(f.foes.size()),143,69,60,0xffffeee0,57,0xff773332);
        art(c,"duihuakuang0/jingdutiao",193,40,975+extraX,40);
        for(Actor a:f.party)line(c,a,-1);
        for(int i=0;i<f.foes.size();i++)line(c,f.foes.get(i),i);
        for(int i=0;i<f.party.size();i++)card(c,f.party.get(i),i);
        if(f.mode<=COMMAND)wheel(c);
        else if(f.mode==TARGET){
            c.save();c.translate(extraX/2,extraY/2);c.scale(COMMAND_SCALE,COMMAND_SCALE,827,466);
            c.save();c.clipRect(446,141,1154,782);
            art(c,"duihuakuang0/zhangdoukuan",446,141,792,641);c.restore();
            targetBadge(c);
            targets(c);
            c.restore();
        }else selector(c);
        footer(c);
        c.restore();
    }
}
