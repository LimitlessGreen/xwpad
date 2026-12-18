# SPDX-License-Identifier: GPL-2.0-or-later
# Finds the crypto library of Mbed TLS and provides the target MbedCrypto::MbedCrypto.
# Ubuntu's Mbed TLS 2.28 ships neither CMake nor pkg-config files, hence this module.
find_path(MbedCrypto_INCLUDE_DIR psa/crypto.h)
if(WIN32)
  set(_mbed_names libmbedcrypto.a mbedcrypto)  # link statically, no extra DLL to ship
elseif(XWPAD_STATIC_MBEDTLS)  # its library version differs between distributions
  set(_mbed_names libmbedcrypto.a)
else()
  set(_mbed_names mbedcrypto)
endif()
find_library(MbedCrypto_LIBRARY NAMES ${_mbed_names})

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(MbedCrypto REQUIRED_VARS MbedCrypto_LIBRARY MbedCrypto_INCLUDE_DIR)

if(MbedCrypto_FOUND AND NOT TARGET MbedCrypto::MbedCrypto)
  add_library(MbedCrypto::MbedCrypto UNKNOWN IMPORTED)
  set_target_properties(MbedCrypto::MbedCrypto PROPERTIES
    IMPORTED_LOCATION "${MbedCrypto_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${MbedCrypto_INCLUDE_DIR}")
  if(WIN32)
    set_property(TARGET MbedCrypto::MbedCrypto PROPERTY INTERFACE_LINK_LIBRARIES bcrypt)
  endif()
endif()
mark_as_advanced(MbedCrypto_INCLUDE_DIR MbedCrypto_LIBRARY)
