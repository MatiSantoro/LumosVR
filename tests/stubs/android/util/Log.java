package android.util;

public final class Log {
    private static int write(String level, String tag, String message) {
        System.err.println(level + "/" + tag + ": " + message);
        return 0;
    }
    public static int i(String tag, String message) { return write("I", tag, message); }
    public static int w(String tag, String message) { return write("W", tag, message); }
    public static int e(String tag, String message) { return write("E", tag, message); }
    public static int e(String tag, String message, Throwable error) {
        write("E", tag, message + ": " + error);
        return 0;
    }
}
