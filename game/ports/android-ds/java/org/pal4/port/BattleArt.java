package org.pal4.port;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Typeface;
import android.util.Log;
import android.util.Xml;
import org.xmlpull.v1.XmlPullParser;
import java.io.BufferedReader;
import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;

// Only the imported data supplies art. Decode once, away from both render loops.
final class BattleArt {
    private static native byte[] nativeArt(String archive, int member);
    private static native int[] nativeTerrain(String data, String area);
    private final Map<String,Bitmap> images = new HashMap<>();
    Typeface face = Typeface.SERIF;

    static final String[] ICONS = {"101","103","106","105"};

    Bitmap get(String key) { return images.get(key); }

    static Bitmap terrain(File root, String area) {
        int[] pixels = nativeTerrain(new File(root,"gamedata").getPath(),area);
        return pixels == null ? null : Bitmap.createBitmap(pixels,960,720,Bitmap.Config.ARGB_8888);
    }

    private Bitmap atlas(String file, int id) {
        byte[] bytes = nativeArt(file,id);
        if (bytes == null) return null;
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inJustDecodeBounds = true;
        BitmapFactory.decodeByteArray(bytes,0,bytes.length,options);
        if (options.outWidth<=0 || options.outHeight<=0 || options.outWidth>2048 || options.outHeight>2048) return null;
        return BitmapFactory.decodeByteArray(bytes,0,bytes.length);
    }

    private void cut(Bitmap sheet,String name,int x,int y,int w,int h) {
        if (sheet!=null && x>=0 && y>=0 && w>0 && h>0 && x<=sheet.getWidth()-w && y<=sheet.getHeight()-h)
            images.put(name,Bitmap.createBitmap(sheet,x,y,w,h));
    }

    private void heads(String archive) throws Exception {
        Bitmap sheet = atlas(archive,3);
        byte[] xml = nativeArt(archive,4);
        if (xml==null || sheet==null) return;
        XmlPullParser parser = Xml.newPullParser();
        parser.setInput(new ByteArrayInputStream(xml),"UTF-8");
        while (parser.next()!=XmlPullParser.END_DOCUMENT) {
            if (parser.getEventType()!=XmlPullParser.START_TAG || !"Image".equals(parser.getName())) continue;
            int x = Integer.parseInt(parser.getAttributeValue(null,"XPos"));
            int y = Integer.parseInt(parser.getAttributeValue(null,"YPos"));
            cut(sheet,"head/"+parser.getAttributeValue(null,"Name"),x,y,64,64);
        }
    }

    private void skin(File root,String key) {
        images.put(key, MapArtwork.readSprite(new File(root,"skins/"+key+".tga")));
    }

    BattleArt(File game) {
        File root=new File(game,"mods/openpal4/gamedatas/ui");
        try (BufferedReader r=Files.newBufferedReader(new File(root,"sprites.txt").toPath())) {
            for(String line;(line=r.readLine())!=null;) {
                int i=line.indexOf('\t');
                if (i<4 || !line.startsWith("set:")) continue;
                String key=line.substring(4,i).replace(" image:","/"), path=line.substring(i+1);
                if (!key.matches("gy0/(hong|lan|huang|mingzikuang|zhangdouditiao|sanjiaob?)|duihuakuang0/(guai|x|jingdutiao|zhangdoukuan|bottonskill)")) continue;
                if (path.matches("sprites/[a-fA-F0-9]+[.]tga"))
                    images.put(key,MapArtwork.readSprite(new File(root,path)));
            }
        } catch (IOException e) { Log.w("PAL4","Battle sprites unavailable",e); }
        try { face=Typeface.createFromFile(new File(root,"fonts/pal4-libian.ttf")); }
        catch (RuntimeException ignored) {}
        skin(root,"battle-text-touxiangkuang");
        skin(root,"battle-text-hkb");
        String archive=new File(game,"gamedata/ui.cpk").getPath();
        Bitmap faces=atlas(archive,0), names=atlas(archive,1), numbers=atlas(archive,2);
        int[] x={0,238,119,862}, y={0,171,57,114};
        for(int i=0;i<4;i++) {
            cut(faces,"role"+i,x[i],i==3?434:518,119,138);
            cut(names,"name"+i,992,y[i],17,57);
        }
        int[] start={45,96,23,0,34,56,86,76,12,66}, width={11,9,11,12,11,10,10,10,11,10};
        for(int i=0;i<10;i++)cut(numbers,Integer.toString(i),start[i],0,width[i],15);
        try { heads(archive); } catch (Exception e) { Log.w("PAL4","Battle icons unavailable",e); }
    }
}
