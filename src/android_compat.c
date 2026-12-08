/* Android API range and pointer compatibility profiles.
 * SPDX-License-Identifier: Apache-2.0 */
#include "android_compat.h"

#include <limits.h>
#include <string.h>

static const struct otg_android_profile_info PROFILES[] = {
    {
        OTG_ANDROID_PROFILE_ID_LEGACY_POINTER,
        OTG_ANDROID_PROFILE_LEGACY_POINTER,
        1,
        29,
        {OTG_ANDROID_AXIS_PER_AXIS, OTG_ANDROID_HOVER_STYLUS},
    },
    {
        OTG_ANDROID_PROFILE_ID_STANDARD_POINTER,
        OTG_ANDROID_PROFILE_STANDARD_POINTER,
        30,
        INT_MAX,
        {OTG_ANDROID_AXIS_COMMON, OTG_ANDROID_HOVER_PUCK},
    },
};

const struct otg_android_profile_info *otg_android_profile_info(
    enum otg_android_profile profile)
{
    if (profile < 0 || profile >= OTG_ANDROID_PROFILE_ID_COUNT) return NULL;
    return &PROFILES[profile];
}

const struct otg_android_profile_info *otg_android_profile_for_api(int api)
{
    if (api < 1) return otg_android_profile_info(OTG_ANDROID_PROFILE_ID_STANDARD_POINTER);
    for (size_t i = 0; i < sizeof(PROFILES) / sizeof(PROFILES[0]); ++i) {
        if (api >= PROFILES[i].min_api && api <= PROFILES[i].max_api) return &PROFILES[i];
    }
    return otg_android_profile_info(OTG_ANDROID_PROFILE_ID_STANDARD_POINTER);
}

bool otg_android_profile_parse(const char *name,
                               enum otg_android_profile *profile)
{
    if (!name || !profile) return false;
    if (!strcmp(name, OTG_ANDROID_PROFILE_LEGACY_POINTER)) {
        *profile = OTG_ANDROID_PROFILE_ID_LEGACY_POINTER;
        return true;
    }
    if (!strcmp(name, OTG_ANDROID_PROFILE_STANDARD_POINTER)) {
        *profile = OTG_ANDROID_PROFILE_ID_STANDARD_POINTER;
        return true;
    }
    return false;
}

bool otg_android_profile_resolve(const char *selection, int api,
                                 struct otg_android_pointer_features *features,
                                 enum otg_android_profile *profile)
{
    if (!selection || !features || !profile) return false;
    const struct otg_android_profile_info *info;
    if (!strcmp(selection, OTG_ANDROID_PROFILE_AUTO)) {
        info = otg_android_profile_for_api(api);
    } else {
        enum otg_android_profile selected;
        if (!otg_android_profile_parse(selection, &selected)) return false;
        info = otg_android_profile_info(selected);
    }
    if (!info) return false;
    *features = info->features;
    *profile = info->id;
    return true;
}
