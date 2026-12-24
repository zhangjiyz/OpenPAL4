package org.pal4.port;

public final class CrashDeviceModelContract {
    private static void check(String brand, String model, String expected) {
        if (!expected.equals(CrashDeviceModel.format(brand, model))) throw new AssertionError(expected);
    }

    public static void main(String[] args) {
        check("OPPO", "PHM110", "OPPO PHM110");
        check("vivo", " vivo  Pad5 ", "vivo Pad5");
        check("HONOR", "honor-VCA", "honor-VCA");
        check("MI", "MIX 4", "MI MIX 4");
        check("unknown", "一加 12", "一加 12");
        check(null, null, "unknown");
        check("OPPO", "PHM110\nother", "OPPO");
        check("a@b", "/data/user/0", "unknown");
        check("a".repeat(33), "x".repeat(97), "unknown");
    }
}
