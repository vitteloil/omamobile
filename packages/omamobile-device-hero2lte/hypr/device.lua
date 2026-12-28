-- SPDX-License-Identifier: MIT
-- hero2lte renders with llvmpipe (no Mali/Panfrost userspace driver): use
-- scale 3 on the 1440x2560 panel and keep the compositor cheap. Installed as
-- /usr/share/omamobile/hypr/device.lua, which omamobile-shell's
-- hypr/phone.lua loads last.
hl.monitor({ output = "", mode = "preferred", position = "auto", scale = 3 })
hl.config({
  decoration = {
    blur = { enabled = false },
    shadow = { enabled = false },
  },
  animations = { enabled = false },
  render = {
    direct_scanout = 1,
    cm_enabled = false,
  },
  misc = {
    -- the boot logo's background, for the moments before a picture is up
    background_color = "rgb(1a1b26)",
    animate_manual_resizes = false,
    animate_mouse_windowdragging = false,
  },
})
