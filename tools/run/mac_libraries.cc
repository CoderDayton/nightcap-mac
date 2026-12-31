// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mac_libraries.h"

#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/coreservices.h"
#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/iokit.h"
#include "nightcap/darwin/libobjc.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/media.h"
#include "nightcap/darwin/opengl.h"
#include "nightcap/darwin/security.h"
#include "nightcap/darwin/systemconfiguration.h"
#include "nightcap/darwin/usr_libs.h"

namespace nightcap::run {

void add_mac_libraries(loader::Linker& linker) {
    linker.add_host_library(nightcap::darwin::make_libsystem());
    linker.add_host_library(nightcap::darwin::make_libobjc());
    linker.add_host_library(nightcap::darwin::make_foundation());
    linker.add_host_library(nightcap::darwin::make_avfoundation());
    linker.add_host_library(nightcap::darwin::make_contacts());
    linker.add_host_library(nightcap::darwin::make_coreml());
    linker.add_host_library(nightcap::darwin::make_usernotifications());
    linker.add_host_library(nightcap::darwin::make_webkit());
    linker.add_host_library(nightcap::darwin::make_forcefeedback());
    linker.add_host_library(nightcap::darwin::make_metal());
    linker.add_host_library(nightcap::darwin::make_corehaptics());
    linker.add_host_library(nightcap::darwin::make_gamecontroller());
    linker.add_host_library(nightcap::darwin::make_cfnetwork());
    linker.add_host_library(nightcap::darwin::make_diskarbitration());
    linker.add_host_library(nightcap::darwin::make_gss());
    linker.add_host_library(nightcap::darwin::make_imageio());
    linker.add_host_library(nightcap::darwin::make_libxml2());
    linker.add_host_library(nightcap::darwin::make_corefoundation());
    linker.add_host_library(nightcap::darwin::make_appkit());
    linker.add_host_library(nightcap::darwin::make_quartzcore());
    linker.add_host_library(nightcap::darwin::make_carbon());
    linker.add_host_library(nightcap::darwin::make_applicationservices());
    linker.add_host_library(nightcap::darwin::make_coregraphics());
    linker.add_host_library(nightcap::darwin::make_colorsync());
    linker.add_host_library(nightcap::darwin::make_iokit());

    linker.add_host_library(nightcap::darwin::make_security());
    linker.add_host_library(nightcap::darwin::make_coretext());
    linker.add_host_library(nightcap::darwin::make_coreaudio());
    linker.add_host_library(nightcap::darwin::make_audiotoolbox());
    linker.add_host_library(nightcap::darwin::make_audiounit());
    linker.add_host_library(nightcap::darwin::make_corevideo());
    linker.add_host_library(nightcap::darwin::make_iosurface());
    linker.add_host_library(nightcap::darwin::make_coremedia());
    linker.add_host_library(nightcap::darwin::make_videotoolbox());
    linker.add_host_library(nightcap::darwin::make_opengl());
    linker.add_host_library(nightcap::darwin::make_systemconfiguration());
    linker.add_host_library(nightcap::darwin::make_network());
    linker.add_host_library(nightcap::darwin::make_uniformtypeidentifiers());
    linker.add_host_library(nightcap::darwin::make_coreservices());
    linker.add_host_library(nightcap::darwin::make_libbsm());
    linker.add_host_library(nightcap::darwin::make_libz());
    linker.add_host_library(nightcap::darwin::make_libresolv());
    linker.add_host_library(nightcap::darwin::make_libiconv());
}

}
