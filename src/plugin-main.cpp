// SPDX-License-Identifier: GPL-3.0-only
#include <obs-module.h>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-radiosub", "en-US")
OBS_MODULE_AUTHOR("liusihang")

namespace radiosub { void registerSource(); }
bool obs_module_load(void)
{
    radiosub::registerSource();
    blog(LOG_INFO,"[OBS RadioSub] loaded (0.1.0)");
    return true;
}
MODULE_EXPORT const char *obs_module_description(void)
{
    return "Offline audio-fingerprint radio and podcast subtitles";
}
