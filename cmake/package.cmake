# SPDX-License-Identifier: MIT
#
# patraque-obd-dash_<version>_arm64.deb, with CPack. The package is made by
# .github/workflows/deb.yml.

set(_doc share/doc/patraque-obd-dash)
# The store takes a program in /usr/bin only if its name starts with the package's.
set_target_properties(patraque PROPERTIES OUTPUT_NAME patraque-obd-dash)
install(TARGETS patraque RUNTIME DESTINATION bin)
install(FILES cmake/patraque.desktop DESTINATION share/APPLaunch/applications)
install(FILES assets/patraque.png DESTINATION share/APPLaunch/share/images)
install(FILES LICENSE DESTINATION ${_doc})
install(FILES LICENSE.template DESTINATION ${_doc} RENAME LICENSE.cardputerzero-template)
install(FILES "${lvgl_SOURCE_DIR}/LICENCE.txt" DESTINATION ${_doc} RENAME LICENSE.lvgl)

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME patraque-obd-dash)
# 0.1.0~pre1 is before 0.1.0 to apt, and 0.1.0-pre1 is after it.
string(REPLACE "-" "~" CPACK_PACKAGE_VERSION "${PATRAQUE_VERSION}")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
set(CPACK_DEBIAN_FILE_NAME "patraque-obd-dash_${PATRAQUE_VERSION}_arm64.deb")
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE arm64)
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Sudrien <_+github@sudrien.net>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "OBD-II dash for the CardputerZero")
set(CPACK_DEBIAN_PACKAGE_SECTION utils)
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Sudrien/patraque-obd-dash")
# Written out, since the build machine is not a Debian 13 to ask.
string(JOIN ", " CPACK_DEBIAN_PACKAGE_DEPENDS
    libc6 libstdc++6 libgcc-s1 libsystemd0 bluez
    libfreetype6 "libpng16-16t64 | libpng16-16" zlib1g fonts-dejavu-core applaunch)
include(CPack)
