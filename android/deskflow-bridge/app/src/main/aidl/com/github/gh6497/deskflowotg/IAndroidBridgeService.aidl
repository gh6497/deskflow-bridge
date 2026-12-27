package com.github.gh6497.deskflowotg;

import android.os.IBinder;

interface IAndroidBridgeService {
    void attachClient(IBinder token);
    boolean start(String host, int port, String name, int width, int height,
                  int mouseMode, int androidApi, boolean autoRotate, boolean tls,
                  String fingerprint);
    void updateDisplay(int width, int height, int rotation);
    void setClipboard(String text);
    String pollClipboard();
    void stop();
    String status();
}
