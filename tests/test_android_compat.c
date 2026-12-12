/* Android API range/profile regression; no ADB or hardware.
 * SPDX-License-Identifier: Apache-2.0 */
#include "android_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(value) do { \
    if (!(value)) { \
        fprintf(stderr, "FAIL %d: %s\n", __LINE__, #value); \
        return 1; \
    } \
} while (0)

int main(void)
{
    const struct otg_android_profile_info *legacy =
        otg_android_profile_for_api(1);
    const struct otg_android_profile_info *legacy_last =
        otg_android_profile_for_api(29);
    const struct otg_android_profile_info *standard =
        otg_android_profile_for_api(30);
    const struct otg_android_profile_info *future =
        otg_android_profile_for_api(100);
    CHECK(legacy && legacy->id == OTG_ANDROID_PROFILE_ID_LEGACY_POINTER);
    CHECK(legacy_last && legacy_last->id == OTG_ANDROID_PROFILE_ID_LEGACY_POINTER);
    CHECK(standard && standard->id == OTG_ANDROID_PROFILE_ID_STANDARD_POINTER);
    CHECK(future && future->id == OTG_ANDROID_PROFILE_ID_STANDARD_POINTER);
    CHECK(otg_android_profile_for_api(OTG_ANDROID_API_UNKNOWN)->id ==
          OTG_ANDROID_PROFILE_ID_STANDARD_POINTER);

    struct otg_android_pointer_features features;
    enum otg_android_profile profile;
    CHECK(otg_android_profile_resolve("auto", 29, &features, &profile));
    CHECK(profile == OTG_ANDROID_PROFILE_ID_LEGACY_POINTER &&
          features.axis_mapping == OTG_ANDROID_AXIS_PER_AXIS &&
          features.hover_tool == OTG_ANDROID_HOVER_STYLUS);
    CHECK(otg_android_profile_resolve("auto", 30, &features, &profile));
    CHECK(profile == OTG_ANDROID_PROFILE_ID_STANDARD_POINTER &&
          features.axis_mapping == OTG_ANDROID_AXIS_COMMON &&
          features.hover_tool == OTG_ANDROID_HOVER_PUCK);
    CHECK(otg_android_profile_resolve("legacy-pointer", 100, &features, &profile));
    CHECK(profile == OTG_ANDROID_PROFILE_ID_LEGACY_POINTER);
    CHECK(!otg_android_profile_resolve("unknown", 30, &features, &profile));
    CHECK(!otg_android_profile_parse("auto", &profile));
    CHECK(!otg_android_profile_resolve("auto", 30, NULL, &profile));
    puts("PASS: Android API range profiles");
    return 0;
}
