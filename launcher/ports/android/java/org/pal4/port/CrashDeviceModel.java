package org.pal4.port;

/** Product labels only. Never use the user-editable device name or a device ID. */
final class CrashDeviceModel {
    private CrashDeviceModel() {}

    static String format(String brand, String model) {
        String make = label(brand, 32);
        String product = label(model, 96);
        if (product.isEmpty()) return make.isEmpty() ? "unknown" : make;
        if (make.isEmpty() || product.equalsIgnoreCase(make)
                || product.regionMatches(true, 0, make + " ", 0, make.length() + 1)
                || product.regionMatches(true, 0, make + "-", 0, make.length() + 1)) {
            return product;
        }
        return make + " " + product;
    }

    private static String label(String raw, int limit) {
        if (raw == null || raw.length() > limit) return "";
        String value = raw.trim();
        if (value.equalsIgnoreCase("unknown") || !value.matches("[\\p{L}\\p{N} ._()+-]+")) {
            return "";
        }
        return value.replaceAll(" +", " ");
    }
}
