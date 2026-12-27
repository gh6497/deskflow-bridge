/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

import android.content.Intent;
import android.os.IBinder;

import com.topjohnwu.superuser.ipc.RootService;

/** Root-hosted version of the same AIDL/native bridge service used by Shizuku. */
public final class AndroidBridgeRootService extends RootService {
    private final AndroidBridgeUserService stub = new AndroidBridgeUserService();

    @Override
    public IBinder onBind(Intent intent) {
        return stub;
    }

    @Override
    public void onDestroy() {
        stub.stop();
    }
}
