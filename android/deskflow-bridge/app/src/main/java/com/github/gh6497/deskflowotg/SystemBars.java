/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

import android.view.View;
import android.view.WindowInsets;

/** Applies system bar insets to edge-to-edge activity roots. */
final class SystemBars {
    private SystemBars() {}

    static void apply(View root) {
        if (root == null) return;
        final int left = root.getPaddingLeft();
        final int top = root.getPaddingTop();
        final int right = root.getPaddingRight();
        final int bottom = root.getPaddingBottom();
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            view.setPadding(left,
                    top + insets.getSystemWindowInsetTop(),
                    right,
                    bottom + insets.getSystemWindowInsetBottom());
            return insets;
        });
        root.requestApplyInsets();
    }
}
