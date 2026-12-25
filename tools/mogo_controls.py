"""Build PNGs for the SiFli EZIP converter. Pillow is only needed to regenerate these files."""
from PIL import Image, ImageDraw
from mogo_assets import SOURCE, masks

# Legacy LVGL descriptor names are referenced by the built-in system controls.
CONTROLS = {
    20: 'batt_bolt_sm:zap',
    28: 'wifi_disconnected:wifi bt_on:bluetooth bt_disconnected:bluetooth headset',
    30: 'cc_lock:lock cc_settings:sliders_horizontal',
    32: 'batt_bolt_lg:zap settings_wifi:wifi settings_display:sun settings_lock:lock '
        'settings_more:ellipsis settings_update:download file_flash:cpu file_sd:folder_input '
        'file_dir:folder file_book:book_open file_image:mogo_screenshot file_doc:file cc_music',
    36: 'notice_close:close',
    40: 'close keyboard cc_next:chevron_right cc_prev:chevron_left',
    44: 'cc_bt:bluetooth cc_wifi:wifi cc_play cc_pause',
    48: 'hide:chevron_down nav_back:chevron_left home:house recent:copy microphone '
        'cc_sun:sun cc_vol cc_vol_mute',
    58: 'cc_portal:folder_sync cc_tone_cool:moon cc_tone_mixed:contrast cc_tone_warm:sun '
        'cc_refresh:refresh_cw cc_touch_guard:lock_keyhole',
    60: 'bt_entry:bluetooth wifi_entry:wifi settings_network:radio_tower usb '
        'wireless_settings:sliders_horizontal password_visible password_hidden:eye_closed',
    64: 'quick:list',
    80: 'bookshelf:library_big power',
    125: 'settings_app:sliders_horizontal portal_app:folder_sync',
}
INVERSE = {'batt_bolt_lg', 'batt_bolt_sm', 'cc_bt', 'cc_wifi', 'cc_sun', 'cc_vol', 'cc_portal',
           'cc_tone_cool', 'cc_tone_mixed', 'cc_tone_warm', 'cc_touch_guard'}


def mask(key, source):
    """Supplement controls the E4P icon table doesn't contain with simple line drawings."""
    im = Image.new('L', (72, 72))
    if key in source:
        im = Image.frombytes('L', im.size, bytes(v * 17 for v in source[key]))
        return im
    d = ImageDraw.Draw(im)
    if key == 'close':
        d.line((14,14,58,58),255,6)
        d.line((14,58,58,14),255,6)
    elif key == 'microphone':
        d.rounded_rectangle((26, 7, 46, 44), 10, outline=255, width=5)
        d.arc((16, 10, 56, 54), 0, 180, 255, 5)
        d.line((36, 54, 36, 64), 255, 5)
        d.line((23, 64, 49, 64), 255, 5)
    elif key == 'headset':
        d.arc((7, 7, 65, 65), 180, 360, 255, 6)
        for x in (7, 51):
            d.rounded_rectangle((x, 33, x+14, 59), 5, outline=255, width=5)
    elif key == 'cc_music':
        d.line((22, 52, 22, 19, 57, 10, 57, 45), 255, 6)
        for x,y in ((14,54),(49,47)):
            d.ellipse((x-9,y-7,x+9,y+7), 255)
    elif key == 'cc_play':
        d.polygon((18, 7, 62, 36, 18, 65), 255)
    elif key == 'cc_pause':
        for x in (16, 44):
            d.rectangle((x, 10, x+11, 62), 255)
    elif key in ('cc_vol', 'cc_vol_mute'):
        d.polygon((5,25,18,25,34,11,34,61,18,47,5,47), 255)
        if key == 'cc_vol':
            for r in (19,30):
                d.arc((36-r,36-r,36+r,36+r),315,45,255,5)
        else:
            d.line((45,26,65,46),255,5)
            d.line((45,46,65,26),255,5)
    elif key == 'keyboard':
        d.rounded_rectangle((3,14,69,58),6,outline=255,width=4)
        for x in range(14,60,11):
            for y in (24,35):
                d.rectangle((x,y,x+4,y+4),255)
        d.line((21,49,51,49),255,4)
    elif key == 'password_visible':
        d.ellipse((5,15,67,57),outline=255,width=5)
        d.ellipse((26,26,46,46),outline=255,width=5)
    else:
        raise ValueError(key)
    return im


def controls():
    icons = dict(masks())
    for size, entries in CONTROLS.items():
        for item in entries.split():
            name, _, src = item.partition(':')
            alpha = mask(src or name, icons)
            if name.endswith('_disconnected'):
                d = ImageDraw.Draw(alpha)
                for ink, width in [(0, 12), (255, 5)]:
                    d.line((9, 9, 63, 63), ink, width)
            for side in ([25, 27, 28, 31, 34] if size == 28 else [size]):
                for inverse in range(1 + (name in INVERSE)):
                    suffix = '_white' if inverse else '' if side == size else f'_h{side}'
                    image = Image.new('RGBA', (side, side), (255 * inverse,) * 3)
                    image.putalpha(alpha.resize(image.size, Image.Resampling.LANCZOS))
                    yield 'ui_icon_' + name + suffix, image


if __name__ == '__main__':
    directory = SOURCE / 'controls'
    directory.mkdir(exist_ok=True)
    for key, image in controls():
        image.save(directory / (key + '.png'))
