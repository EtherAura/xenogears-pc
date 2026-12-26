package io.github.etheraura.xgport;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.MalformedURLException;
import java.net.URL;

// One HTTP request of the game's (port/src/system/http.c, through XgActivity.http), on a thread of its
// own, so that the game can give it up while it connects or waits. https only (local: plain http too,
// for the tests' own server; http.c says for which address); redirects followed for GET when asked for,
// to https only (HttpURLConnection keeps to one protocol); 15 s to connect, 30 s without data. Nothing
// is sent but what the caller gives. The results are there once ended() says so. Java's own classes
// alone, so that a JDK runs it too (tools/test_android_http.py).
final class XgHttp extends Thread {
    int status;    // the answer's; 0: none came
    byte[] answer; // its whole body, whatever the status
    String why;    // the failure's text, null: none

    private final String method, url, agent, type;
    private final byte[] body;
    private final int limit;
    private final boolean redirects, local;
    private volatile HttpURLConnection connection;
    private volatile InputStream stream;
    private volatile boolean cancelled;

    XgHttp(String method, String url, String agent, String type, byte[] body, int limit, boolean redirects,
           boolean local) {
        super("http");
        setDaemon(true);
        this.method = method;
        this.url = url;
        this.agent = agent;
        this.type = type;
        this.body = body;
        this.limit = limit;
        this.redirects = redirects;
        this.local = local;
    }

    // The request is over, waited for ms at most.
    boolean ended(int ms) {
        try {
            join(ms);
        } catch (InterruptedException e) {
            // asked again soon
        }
        return !isAlive();
    }

    // Nobody waits for the request any more: its connection and stream closed, on a daemon thread, since
    // that can wait for a read under way.
    void cancel() {
        cancelled = true;
        HttpURLConnection c = connection;
        InputStream in = stream;
        if (c != null || in != null) {
            Thread stopper = new Thread(() -> {
                try {
                    if (c != null) c.disconnect();
                } finally {
                    if (in != null) {
                        try {
                            in.close();
                        } catch (IOException e) {
                            // already closing
                        }
                    }
                }
            }, "http cancel");
            stopper.setDaemon(true);
            stopper.start();
        }
    }

    @Override
    public void run() {
        try {
            answer = exchange();
        } catch (Throwable e) {
            why = e.toString();
        }
    }

    private void checkProtocol(URL at, String text) throws IOException {
        if (!local && !"https".equals(at.getProtocol())) throw new IOException(text);
    }

    private byte[] exchange() throws IOException {
        if (cancelled) throw new IOException("stopped");
        URL at;
        try {
            at = new URL(url);
        } catch (MalformedURLException e) {
            throw new IOException("not an https URL");
        }
        checkProtocol(at, "not an https URL");
        if (cancelled) throw new IOException("stopped");
        HttpURLConnection c = (HttpURLConnection) at.openConnection();
        connection = c;
        try {
            if (cancelled) throw new IOException("stopped");
            c.setRequestMethod(method);
            c.setInstanceFollowRedirects(redirects && body == null && "GET".equals(method));
            c.setConnectTimeout(15000);
            c.setReadTimeout(30000);
            c.setUseCaches(false);
            c.setRequestProperty("User-Agent", agent);
            if (body != null) {
                c.setDoOutput(true);
                c.setRequestProperty("Content-Type", type);
                // Avoid setFixedLengthStreamingMode: HttpURLConnection throws HttpRetryException on HTTP 401 in
                // streaming mode and drops getErrorStream(), losing JSON auth/token error bodies.
                try (OutputStream out = c.getOutputStream()) {
                    out.write(body);
                }
            }
            int code = c.getResponseCode();
            checkProtocol(c.getURL(), "redirected off https");
            status = code;
            byte[] whole = read(code < 400 ? c.getInputStream() : c.getErrorStream());
            long announced = c.getContentLengthLong(); // -1: not said
            if (whole.length < announced) { // not every HttpURLConnection fails by itself
                throw new IOException("the connection broke off after " + whole.length + " of " + announced + " bytes");
            }
            return whole;
        } finally {
            connection = null;
            c.disconnect();
        }
    }

    private byte[] read(InputStream from) throws IOException {
        if (cancelled) {
            if (from != null) {
                try {
                    from.close();
                } catch (IOException e) {
                    // already stopped
                }
            }
            throw new IOException("stopped");
        }
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        if (from == null) return new byte[0]; // an error without a body
        try (InputStream in = from) {
            stream = in;
            if (cancelled) throw new IOException("stopped");
            byte[] chunk = new byte[4096];
            for (int n; (n = in.read(chunk)) > 0; ) {
                if (cancelled) throw new IOException("stopped");
                if (limit < 0 || (long) bytes.size() + n > limit) {
                    throw new IOException("longer than " + limit + " bytes");
                }
                bytes.write(chunk, 0, n);
            }
            if (cancelled) throw new IOException("stopped");
        } finally {
            stream = null;
        }
        return bytes.toByteArray();
    }
}
