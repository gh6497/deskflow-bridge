/* Android API range and pointer compatibility profiles.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef OTG_ANDROID_COMPAT_H
#define OTG_ANDROID_COMPAT_H

#include <stdbool.h>

#define OTG_ANDROID_PROFILE_AUTO "auto"
#define OTG_ANDROID_PROFILE_LEGACY_POINTER "legacy-pointer"
#define OTG_ANDROID_PROFILE_STANDARD_POINTER "standard-pointer"

#define OTG_ANDROID_API_UNKNOWN (-1)

enum otg_android_profile {
    OTG_ANDROID_PROFILE_ID_LEGACY_POINTER,
    OTG_ANDROID_PROFILE_ID_STANDARD_POINTER,
    OTG_ANDROID_PROFILE_ID_COUNT,
};

enum otg_android_axis_mapping {
    OTG_ANDROID_AXIS_COMMON,
    OTG_ANDROID_AXIS_PER_AXIS,
};

enum otg_android_hover_tool {
    OTG_ANDROID_HOVER_PUCK,
    OTG_ANDROID_HOVER_STYLUS,
};

/* Features selected by an Android compatibility profile. The input mode,
 * such as relative pointer or touch-click, remains an independent user
 * option. */
struct otg_android_pointer_features {
    enum otg_android_axis_mapping axis_mapping;
    enum otg_android_hover_tool hover_tool;
};

struct otg_android_profile_info {
    enum otg_android_profile id;
    const char *name;
    int min_api;
    int max_api;
    struct otg_android_pointer_features features;
};

/* Return the built-in profile selected by an API range. Unknown API values
 * use the current standard profile. */
const struct otg_android_profile_info *otg_android_profile_for_api(int api);

const struct otg_android_profile_info *otg_android_profile_info(
    enum otg_android_profile profile);

/* Resolve either "auto" or a concrete profile name. `api` may be unknown. */
bool otg_android_profile_resolve(const char *selection, int api,
                                 struct otg_android_pointer_features *features,
                                 enum otg_android_profile *profile);

bool otg_android_profile_parse(const char *name,
                               enum otg_android_profile *profile);

#endif /* OTG_ANDROID_COMPAT_H */
