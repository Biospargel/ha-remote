/**
 ******************************************************************************
 * @file    Assets.hpp
 * @brief   Declarations of the generated fonts under assets/.
 *
 * The definitions are generated from assets/assets.json by
 * Utilities/Scripts/lvgl_assets/lvgl_assets.py.
 ******************************************************************************
 */

#ifndef ASSETS_HPP
#define ASSETS_HPP

#include "lvgl.h"

// The generated definitions are C, so the names must not be mangled. GCC
// leaves global variables unmangled anyway; MSVC (the PC simulator) does not.
#ifdef __cplusplus
extern "C" {
#endif

LV_FONT_DECLARE(poppins_semibold_20);   // selected row: long names
LV_FONT_DECLARE(poppins_semibold_24);   // selected row: name
LV_FONT_DECLARE(poppins_semibold_14);   // state words, hints
LV_FONT_DECLARE(poppins_medium_16);     // rows next to the selection
LV_FONT_DECLARE(poppins_medium_14);     // outer rows

#ifdef __cplusplus
} // extern "C"
#endif

#endif // ASSETS_HPP
