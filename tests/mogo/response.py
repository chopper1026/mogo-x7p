"""Exercise the production Ring-LUT, touch and scheduler paths without a board."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
panel = (root / 'src/boards/epd_e0470a03_57x/reference57/epd_e0470a03.c').read_text()
touch = (root / 'boards/sf32lb57-epd-gyd7n6/bsp_touch_ft5446.c').read_text()
runtime = (root / 'src/platform/epd_operation_runtime.c').read_text()
bridge = (root / 'src/platform/epd_memory_sdk.c').read_text()


def section(source, start, end):
    at = source.index(start)
    return source[at:source.index(end, at)]


def function(source, signature):
    return section(source, signature, '\n}') + '\n}\n'


with tempfile.TemporaryDirectory(prefix='x7p-response-') as name:
    out = Path(name)
    for header in ('rtthread.h', 'rthw.h'):
        (out / header).touch()
    (out / 'tiles.inc').write_text(section(panel, '#define PIPE_EPOCHS', '#define APP_ERASE_POLARITY'))
    (out / 'inject.inc').write_text(
        function(panel, 'static void pipe_prune_erases(') +
        section(panel, 'static EPD_GRAY_HOT uint8_t pipe_encode_idx', 'static void finish_pipe_request') +
        function(panel, 'static const uint8_t *pipe_repaint_map(') +
        function(panel, 'static EPD_GRAY_HOT unsigned apply_fast_polish(') +
        function(panel, 'static void pipe_wake_producer(') +
        function(panel, 'static bool pipe_accepting(') +
        function(panel, 'bool epd_display_pipe_sync(') +
        function(panel, 'static void pipe_init_tiles_lazy(') +
        function(panel, 'static void pipe_prepare_buffers(') +
        section(panel, 'static inline void pipe_note_erase(', 'void epd_display_pipe_request_stop('))
    (out / 'ft.inc').write_text(
        section(touch, '#define FT_DEV_ADDR', '/* function and value') +
        section(touch, 'static void irq_handler(void *arg);', 'static unsigned touch_recovery_attempts') +
        function(touch, 'bool bsp_touch_ft5446_active(') +
        function(touch, 'bool bsp_touch_ft5446_poll_contact(') +
        section(touch, 'static rt_err_t touch_mask_irq_locked(', 'static rt_err_t write_reg(') +
        function(touch, 'static void touch_queue_contact(') +
        function(touch, 'rt_err_t bsp_touch_ft5446_set_poll_standby(') +
        function(touch, 'static rt_err_t read_point(') +
        function(touch, 'static void irq_handler(void *arg)\n{'))
    (out / 'runtime.inc').write_text(
        function(runtime, 'void epd_operation_runtime_wake(void)\n{') +
        function(bridge, 'rt_err_t rt_memheap_owner_resolve('))
    for suite in ('pipe_inject', 'touch_sampling', 'admission'):
        exe = out / suite
        subprocess.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all', '-I' + name,
                        '-Isrc/boards/epd_e0470a03_57x', '-Isrc/platform',
                        'tests/mogo/' + suite + '.c', '-o', exe], cwd=root, check=True)
        subprocess.run([exe], cwd=out, check=True)
