package org.pal4.port;

import android.content.Context;
import android.os.Environment;
import java.io.File;

/** 每次游戏会话固定一个资源根目录；原生运行时和媒体后端共用。 */
final class GameDataDirectory {
    private GameDataDirectory() {}

    static final String INTERNAL = "internal";
    static final String SD = "sd";

    static String label(String location) {
        return SD.equals(location) ? "SD 卡" : "内部存储";
    }

    static String selectedLocation(Context context,String requested) {
        return requested==null
            ?context.getSharedPreferences("game_storage",Context.MODE_PRIVATE).getString("location",INTERNAL)
            :requested;
    }

    // Resolve the PAL4 root without creating any gamedata or changing storage preferences.
    static File root(Context context,String requested) {
        String location=selectedLocation(context,requested);
        if(!INTERNAL.equals(location) && !SD.equals(location))
            throw new IllegalArgumentException("未知游戏资源位置");
        File base=null;
        if(INTERNAL.equals(location))base=context.getExternalFilesDir(null);
        else for(File candidate:context.getExternalFilesDirs(null)) {
            if(candidate!=null && Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(candidate))
                && Environment.isExternalStorageRemovable(candidate)) { base=candidate;break; }
        }
        if(base==null || !Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(base)))
            throw new IllegalStateException(SD.equals(location)?"SD 卡未插入或不可写，请插入 SD 卡或选择内部存储。":"内部存储不可用。");
        return new File(base,"PAL4");
    }

    // Measure the app's volume, not PAL4 itself: the first import has no PAL4 directory yet.
    static long availableBytes(Context context, String location) {
        try {
            File base = root(context, location).getParentFile();
            return base != null && base.isDirectory() && base.canWrite() ? base.getUsableSpace() : -1L;
        } catch (RuntimeException unavailable) {
            return -1L;
        }
    }

    // Only an explicit player choice or a successful import/launch may change the default.
    static void remember(Context context,String location) {
        if(location==null || location.equals(selectedLocation(context,null)))return;
        if(!context.getSharedPreferences("game_storage",Context.MODE_PRIVATE).edit().putString("location",location).commit())
            throw new IllegalStateException("无法保存资源位置设置");
    }

    static File open(Context context,String requested) {
        File base=root(context,requested);
        File data=new File(base,"gamedata");
        for(File directory:new File[]{data,new File(base,"save"),new File(data,"Music"),new File(data,"PALWorld"),new File(data,"PALSound")})
            if(!directory.isDirectory() && !directory.mkdirs())throw new IllegalStateException("无法创建资源目录："+directory);
        if(!data.canRead() || !data.canWrite())throw new IllegalStateException("资源目录不可读写："+data);
        return data;
    }
}
