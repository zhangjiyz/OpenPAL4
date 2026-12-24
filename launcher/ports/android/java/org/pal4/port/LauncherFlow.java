package org.pal4.port;

/**
 * Main-thread bridge. Retain across configuration changes. A late worker callback
 * after close is ignored rather than addressing a recycled native pointer.
 */
final class LauncherFlow implements AutoCloseable {
    static { System.loadLibrary("pal4_launcher"); }
    private long handle = create();

    private static native long create();
    private static native void destroy(long handle);
    private static native boolean checking(long handle);
    private static native boolean beginCheck(long handle);
    private static native boolean finishCheck(long handle, boolean success, boolean available, long size);
    private static native boolean details(long handle, boolean show);
    private static native boolean download(long handle);
    private static native boolean finishDownload(long handle, boolean success);
    private static native void endInstall(long handle);
    private static native boolean beginImport(long handle, boolean saves);
    private static native void finishImport(long handle, boolean success);
    private static native boolean busy(long handle);
    private static native int progress(long handle, long done, long total);

    boolean checking() { return handle != 0 && checking(handle); }
    boolean beginCheck() { return handle != 0 && beginCheck(handle); }
    boolean finishCheck(boolean success, boolean available, long size) {
        return handle != 0 && finishCheck(handle, success, available, size);
    }
    boolean details(boolean show) { return handle != 0 && details(handle, show); }
    boolean download() { return handle != 0 && download(handle); }
    boolean finishDownload(boolean success) { return handle != 0 && finishDownload(handle, success); }
    void endInstall() { if (handle != 0) endInstall(handle); }
    boolean beginImport(boolean saves) { return handle != 0 && beginImport(handle, saves); }
    void finishImport(boolean success) { if (handle != 0) finishImport(handle, success); }
    boolean busy() { return handle != 0 && busy(handle); }
    int progress(long done, long total) { return handle == 0 ? -1 : progress(handle, done, total); }

    @Override public void close() {
        if (handle != 0) destroy(handle);
        handle = 0;
    }
}
