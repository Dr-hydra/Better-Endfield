package dev.betterendfield.next;

/** The embedded workshop, its sign-in flow and ordinary browser links have distinct scopes. */
final class WorkshopLinks {
    static final String HOST = "endfield.03250799.xyz";
    static final String HOME = "https://" + HOST + "/endfield/";

    static boolean workshop(String scheme, String host, String user, int port, String path) {
        return "https".equals(scheme) && HOST.equals(host) && user == null && (port == -1 || port == 443)
                && path != null && path.startsWith("/endfield/");
    }

    static boolean signIn(String scheme, String host, String user, int port, String path, String currentHost) {
        return "https".equals(scheme) && "github.com".equals(host) && user == null && (port == -1 || port == 443)
                && ((path != null && path.startsWith("/login")) || "github.com".equals(currentHost));
    }

    static boolean browser(String scheme, String host, String user) {
        return ("http".equals(scheme) || "https".equals(scheme)) && host != null && !host.isEmpty() && user == null;
    }

    private WorkshopLinks() {}
}
