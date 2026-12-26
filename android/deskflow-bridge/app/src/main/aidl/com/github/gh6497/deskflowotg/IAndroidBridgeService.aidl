package com.github.gh6497.deskflowotg;

import android.os.IBinder;

interface IAndroidBridgeService {
    void attachClient(IBinder token);
    boolean start(String host, int port, String name, int width, int height,
                  int mouseMode, int androidApi, boolean tls, String fingerprint);
    void stop();
    String status();
}
