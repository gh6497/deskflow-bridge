package com.github.gh6497.deskflowotg;

import android.os.IBinder;

interface IAndroidBridgeService {
    void attachClient(IBinder token);
    boolean start(String host, int port, String name, int width, int height,
                  int mouseMode, int androidApi, double sensitivity, int pointerSpeed,
                  double cursorScale, boolean clipboard,
                  String unlockPin, boolean tls, String fingerprint);
    void updateDisplay(int width, int height, int rotation);
    void setClipboardEnabled(boolean enabled);
    boolean takeUnlockRequest();
    void setUnlockState(boolean valid, boolean locked);
    void setClipboard(String text);
    String pollClipboard();
    void stop();
    String status();
}
