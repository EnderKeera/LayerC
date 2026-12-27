# Game Bar package identity. Windows derives the package family name from the
# name and publisher, so these two values are the only place either is set.
# The defaults are the sideload identity; a signing certificate's subject or a
# Partner Center reservation replaces them without a source change.
set(LAYERC_GAMEBAR_PACKAGE_NAME "LayerC.GameBar.v1" CACHE STRING
    "MSIX Identity Name of the Game Bar companion")
set(LAYERC_GAMEBAR_PUBLISHER "CN=LayerC" CACHE STRING
    "MSIX Identity Publisher; must equal the signing certificate's subject")

if(NOT LAYERC_GAMEBAR_PACKAGE_NAME MATCHES "^[-.A-Za-z0-9]+$")
    message(FATAL_ERROR "LAYERC_GAMEBAR_PACKAGE_NAME may hold only letters, digits, '.' and '-'")
endif()
string(LENGTH "${LAYERC_GAMEBAR_PACKAGE_NAME}" _gamebar_name_length)
if(_gamebar_name_length LESS 3 OR _gamebar_name_length GREATER 50)
    message(FATAL_ERROR "LAYERC_GAMEBAR_PACKAGE_NAME must have 3 to 50 characters")
endif()
if(NOT LAYERC_GAMEBAR_PUBLISHER MATCHES "^[A-Za-z0-9.]+=" OR
        LAYERC_GAMEBAR_PUBLISHER MATCHES "[\r\n]")
    message(FATAL_ERROR "LAYERC_GAMEBAR_PUBLISHER must be a certificate subject such as CN=LayerC")
endif()

string(REPLACE "\\" "\\\\" LAYERC_GAMEBAR_PUBLISHER_CPP "${LAYERC_GAMEBAR_PUBLISHER}")
string(REPLACE "\"" "\\\"" LAYERC_GAMEBAR_PUBLISHER_CPP "${LAYERC_GAMEBAR_PUBLISHER_CPP}")
string(REPLACE "&" "&amp;" LAYERC_GAMEBAR_PUBLISHER_XML "${LAYERC_GAMEBAR_PUBLISHER}")
string(REPLACE "<" "&lt;" LAYERC_GAMEBAR_PUBLISHER_XML "${LAYERC_GAMEBAR_PUBLISHER_XML}")
string(REPLACE "\"" "&quot;" LAYERC_GAMEBAR_PUBLISHER_XML "${LAYERC_GAMEBAR_PUBLISHER_XML}")

configure_file(cmake/gamebar_identity.hpp.in
    "${LAYERC_GENERATED_INCLUDE_DIR}/layerc/gamebar/package_identity.hpp" @ONLY)
