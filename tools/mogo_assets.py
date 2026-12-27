"""Generate X7pro assets from the E4P masks and lossless lock screen. No board code."""
from pathlib import Path
import re
import zlib

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "assets/mogo"
READER = ["list", "bookmark", "type", "sliders_horizontal", "animate_circle_chevron_left", "bookmark_check"]
SHELF = ["pager_chevron_first", "chevron_left", "chevron_right", "pager_chevron_last",
         "search", "chevron_down", "refresh_cw", "bookmark_check", "check",
         "chevron_up", "library_big", "folder_open", "eye_closed", "book_open", "bookmark",
         "plus", "ellipsis", "folder", "folder_input", "undo_2", "mogo_trash"]
WALLPAPER = ["moon", "power", "book_open", "check", "clock", "chevron_right", "folder"]
HOME = ["sun", "usb", "wifi", "radio_tower", "refresh_cw", "chevron_right", "book_open", "chart_column", "zap", "clock"]
INPUT = ["chevron_left", "chevron_right", "pager_chevron_first", "pager_chevron_last",
         "chevron_up", "chevron_down", "check"]
FILES = ["wifi","radio_tower","usb","download","book_open","type","ticket","bookmark","contrast","folder","folder_open","folder_input","folder_sync",
         "file","pager_chevron_first","chevron_left","chevron_right","pager_chevron_last"]
QUICK = ["wifi", "bluetooth", "refresh_cw", "sun", "cpu", "lock", "mogo_screenshot", "contrast", "thermometer"]
SETTINGS = ["wifi","bluetooth","clock","type","refresh_cw","eye_closed","moon","library_big",
            "ticket","sliders_horizontal","text_align_start","book_open","signpost","download","chart_column","zap","maximize_2"]
POWER = [("power",48), ("power",36), ("rotate_cw",34), ("chevron_right",30), ("check",32)]
STATUS = [("wifi",28), ("bluetooth",28), ("zap",30), ("zap",24)]
TABS = ["house", "library_big", "folder_open", "sliders_horizontal"]


def masks():
    text = (SOURCE / "ui_icons.h").read_text()
    names = re.findall(r"^    UI_ICON_(\w+),", text, re.M)
    offsets = list(map(int, re.findall(r"\d+", text.split("ui_icon_offsets")[1].split("{")[1].split("}")[0])))
    data = bytes(int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]{2}", text.split("ui_icon_rle[]")[1]))
    if names[-1] != "COUNT" or len(offsets) != len(names) or offsets[-1] != len(data):
        raise ValueError("E4P icon table")
    for name, pos, end in zip(names, offsets, offsets[1:]):
        out = bytearray()
        while pos < end:
            cmd = data[pos]
            pos += 1
            n = (cmd & 127) + 1
            if len(out) % 36 + n > 36:
                raise ValueError(name)
            if cmd & 128:
                out.extend([data[pos]] * n)
                pos += 1
            else:
                out.extend(data[pos:pos+n])
                pos += n
        if pos != end or len(out) != 72 * 36:
            raise ValueError(name)
        yield name.lower(), bytes(v for b in out for v in (b >> 4, b & 15))


def tab_mask(src, side=44, ink=0):
    # Match ui_kit.c Q16 interpolation and rounding on the white navigation bar.
    step = (72 << 16) // side
    axis = [divmod(i * step + step // 2 - 32768, 65536) for i in range(side)]
    out = []
    for y, fy in axis:
        for x, fx in axis:
            i = 72 * y + x
            a = (src[i] * (65536-fx) + src[i+1] * fx) >> 16
            b = (src[i+72] * (65536-fx) + src[i+73] * fx) >> 16
            alpha = (a * (65536-fy) + b * fy) >> 16
            out.append(15 - ((15-ink)*alpha+7)//15)
    return bytes(a << 4 | b for a, b in zip(out[::2], out[1::2]))


def toolbar_mask(src):
    # Quantize after resampling so even the edges use only black and white.
    return bytes((0xf0 if b & 0x80 else 0) | (0x0f if b & 8 else 0)
                 for b in tab_mask(src, 40))


def array(name, data):
    rows = [",".join(map(str, data[i:i+32])) for i in range(0, len(data), 32)]
    return "static const unsigned char " + name + "[] = {\n" + ",\n".join(rows) + "\n};\n"


def weather_masks():
    masks = (SOURCE / "weather_backgrounds.bin").read_bytes()
    if len(masks) != 9 * 77 * 448:
        raise ValueError("weather mask dimensions")
    return [zlib.compress(masks[i:i+34496],9) for i in range(0,len(masks),34496)]


def nav_tiles():
    from hashlib import sha256
    data = (SOURCE / "nav_themes.bin").read_bytes()
    if sha256(data).hexdigest() != "abcc900d2f0233c85908a0267fb02f0346ee736c14607ee0536e9c335d346ec5":
        raise ValueError("E4P navigation tiles")
    return data


def lock_columns(logo):
    """Pack the lossless E4P row pairs directly in the native GRAY4 canvas layout."""
    def pixel(x, y):
        return (logo[y*342 + x//2] >> (4*(x & 1))) & 15
    return bytes(pixel(x,y) | pixel(x,y+1) << 4 for x in range(684) for y in range(0,1216,2))


def resources():
    icons = dict(masks())
    logo = (SOURCE / "lock_4bpp.bin").read_bytes()
    if len(logo) != 684 * 1216 // 2:
        raise ValueError("lock screen dimensions")
    avatar = (SOURCE / "avatar_4bpp.bin").read_bytes()
    if len(avatar) != (60*60+82*82)//2:
        raise ValueError("avatar dimensions")
    scenes = weather_masks()
    return (array("mogo_tabs", b"".join(tab_mask(icons[n]) for n in TABS)),
            array("mogo_lock_z", zlib.compress(lock_columns(logo), 9)),
            array("mogo_reader_icons", b"".join(toolbar_mask(icons[n]) for n in READER)),
            array("mogo_shelf_icons", b"".join(tab_mask(icons[n], 34) for n in SHELF)),
            array("mogo_wallpaper_icons", b"".join(tab_mask(icons[n], 34) for n in WALLPAPER)
                  + tab_mask(icons["power"], 58)),
            array("mogo_home_icons", b"".join(tab_mask(icons[n], 32) for n in HOME))
            + array("mogo_home_avatar", avatar[:1800]),
            array("mogo_weather_masks", b"".join(scenes))
            + "static const unsigned short mask_sizes[] = {" +
              ",".join(str(len(m)) for m in scenes) + "};\n",
            array("mogo_gray_test", (SOURCE / "display-test.png").read_bytes()),
            array("mogo_charge_icons", tab_mask(icons["zap"],32)+tab_mask(icons["check"],32)),
            array("mogo_quick_icons", b"".join(tab_mask(icons[n], 44) for n in QUICK)),
            array("mogo_input_icons", b"".join(tab_mask(icons[n],26) for n in INPUT)
                  + tab_mask(icons["animate_circle_chevron_left"],52)
                  + tab_mask(icons["rotate_cw"],30))
            + array("mogo_page_back", tab_mask(icons["animate_circle_chevron_left"],48)),
            array("mogo_nav_tiles", nav_tiles()),
            array("mogo_file_icons", b"".join(tab_mask(icons[n],36) for n in FILES)),
            array("mogo_status_icons", b"".join(tab_mask(icons[n], size) for n,size in STATUS)),
            array("mogo_settings_icons", b"".join(tab_mask(icons[n],26) for n in SETTINGS))
            + array("mogo_avatar_check", tab_mask(icons["check"],28))
            + array("mogo_settings_avatar", avatar[1800:]),
            array("mogo_theme_icons", b"".join(tab_mask(icons[n],32) for n in
                  ("chevron_left","chevron_right","house","check","refresh_cw","download"))),
            "".join(array(f"dialog_{name}_{size}",tab_mask(icons[name],size)) for name,size in POWER))


if __name__ == "__main__":
    for name, text in zip(("tabs.inc", "lock.inc", "reader.inc", "shelf.inc", "wallpaper.inc", "home.inc", "weather.inc", "gray.inc", "charge.inc", "quick.inc", "input.inc", "nav.inc", "files.inc", "status.inc", "settings.inc", "theme_icons.inc", "power.inc"), resources()):
        (SOURCE / name).write_text(text)
