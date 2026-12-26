/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

import android.os.ParcelFileDescriptor;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.security.cert.CertificateException;
import java.security.cert.X509Certificate;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicBoolean;

import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509TrustManager;

/** Relays a native socketpair to a Deskflow TLS socket using Android's TLS stack. */
final class AndroidTlsProxy {
    private AndroidTlsProxy() {}

    static void start(ParcelFileDescriptor descriptor, String host, int port,
                      String fingerprint) {
        Thread relay = new Thread(() -> run(descriptor, host, port, fingerprint),
                "deskflow-tls-relay");
        relay.setDaemon(true);
        relay.start();
    }

    private static void run(ParcelFileDescriptor descriptor, String host, int port,
                            String fingerprint) {
        final AtomicBoolean closed = new AtomicBoolean(false);
        final Object socketLock = new Object();
        final SSLSocket[] socket = new SSLSocket[1];
        try (ParcelFileDescriptor readDescriptor = descriptor.dup();
             InputStream nativeInput = new ParcelFileDescriptor.AutoCloseInputStream(readDescriptor);
             OutputStream nativeOutput = new ParcelFileDescriptor.AutoCloseOutputStream(descriptor)) {
            Thread toTls = new Thread(() -> {
                byte[] buffer = new byte[16 * 1024];
                try {
                    while (!closed.get()) {
                        int count = nativeInput.read(buffer);
                        if (count < 0) break;
                        int offset = 0;
                        while (offset < count && !closed.get()) {
                            SSLSocket current = ensureSocket(socketLock, socket, host, port, fingerprint);
                            if (current == null) {
                                sleepBeforeRetry();
                                continue;
                            }
                            try {
                                current.getOutputStream().write(buffer, offset, count - offset);
                                current.getOutputStream().flush();
                                offset = count;
                            } catch (IOException exception) {
                                closeSocket(socketLock, socket, current);
                            }
                        }
                    }
                } catch (IOException ignored) {
                } finally {
                    closed.set(true);
                    closeSocket(socketLock, socket, null);
                }
            }, "deskflow-tls-upstream");

            Thread fromTls = new Thread(() -> {
                byte[] buffer = new byte[16 * 1024];
                try {
                    while (!closed.get()) {
                        SSLSocket current = ensureSocket(socketLock, socket, host, port, fingerprint);
                        if (current == null) {
                            sleepBeforeRetry();
                            continue;
                        }
                        try {
                            int count = current.getInputStream().read(buffer);
                            if (count < 0) {
                                closeSocket(socketLock, socket, current);
                                continue;
                            }
                            nativeOutput.write(buffer, 0, count);
                            nativeOutput.flush();
                        } catch (IOException exception) {
                            closeSocket(socketLock, socket, current);
                        }
                    }
                } catch (RuntimeException ignored) {
                } finally {
                    closed.set(true);
                    closeSocket(socketLock, socket, null);
                }
            }, "deskflow-tls-downstream");

            toTls.setDaemon(true);
            fromTls.setDaemon(true);
            toTls.start();
            fromTls.start();
            toTls.join();
            closed.set(true);
            closeSocket(socketLock, socket, null);
            fromTls.interrupt();
            fromTls.join(1000L);
        } catch (Exception ignored) {
            closeSocket(socketLock, socket, null);
        }
    }

    private static SSLSocket ensureSocket(Object lock, SSLSocket[] holder, String host,
                                          int port, String fingerprint) {
        synchronized (lock) {
            if (holder[0] != null && !holder[0].isClosed()) return holder[0];
            try {
                final String expected = normalizeFingerprint(fingerprint);
                X509TrustManager trustManager = new PinningTrustManager(expected);
                SSLContext context = SSLContext.getInstance("TLS");
                context.init(null, new TrustManager[]{trustManager}, new SecureRandom());
                SSLSocket socket = (SSLSocket) context.getSocketFactory().createSocket();
                socket.connect(new InetSocketAddress(host, port), 5000);
                socket.setUseClientMode(true);
                socket.startHandshake();
                holder[0] = socket;
                return socket;
            } catch (Exception exception) {
                closeSocket(lock, holder, null);
                return null;
            }
        }
    }

    private static void closeSocket(Object lock, SSLSocket[] holder, SSLSocket expected) {
        synchronized (lock) {
            if (expected != null && holder[0] != expected) return;
            SSLSocket current = holder[0];
            holder[0] = null;
            if (current != null) {
                try { current.close(); } catch (IOException ignored) { }
            }
        }
    }

    private static void sleepBeforeRetry() {
        try { Thread.sleep(500L); }
        catch (InterruptedException exception) { Thread.currentThread().interrupt(); }
    }

    private static final class PinningTrustManager implements X509TrustManager {
        private final String expected;

        PinningTrustManager(String expected) { this.expected = expected; }

        @Override
        public void checkClientTrusted(X509Certificate[] chain, String authType) { }

        @Override
        public void checkServerTrusted(X509Certificate[] chain, String authType)
                throws CertificateException {
            if (chain == null || chain.length == 0) {
                throw new CertificateException("Deskflow did not provide a server certificate");
            }
            try {
                String actual = hex(MessageDigest.getInstance("SHA-256")
                        .digest(chain[0].getEncoded()));
                if (!actual.equals(expected)) {
                    throw new CertificateException("Deskflow TLS fingerprint mismatch");
                }
            } catch (CertificateException exception) {
                throw exception;
            } catch (Exception exception) {
                throw new CertificateException("Could not verify Deskflow certificate", exception);
            }
        }

        @Override
        public X509Certificate[] getAcceptedIssuers() { return new X509Certificate[0]; }
    }

    private static String normalizeFingerprint(String value) throws CertificateException {
        if (value == null) throw new CertificateException("TLS fingerprint is required");
        String normalized = value.trim().toLowerCase(Locale.ROOT);
        if (normalized.startsWith("v2:sha256:")) normalized = normalized.substring(10);
        normalized = normalized.replace(":", "").replace("-", "")
                .replace(" ", "").replace("\t", "");
        if (normalized.length() != 64 || !normalized.matches("[0-9a-f]{64}")) {
            throw new CertificateException("Invalid TLS fingerprint");
        }
        return normalized;
    }

    private static String hex(byte[] bytes) {
        StringBuilder result = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) result.append(String.format(Locale.ROOT, "%02x", value & 0xff));
        return result.toString();
    }
}
