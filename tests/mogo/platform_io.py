"""Exercise the production mutex and CMD53 paths with a host bus and allocator."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
storage = (root / 'src/services/storage.c').read_text()
sdio = (root / 'SiFli-SDK/customer/peripherals/wifi/aic8800d40-n/platform/hal/sdio_port.c').read_text()


def section(text, start, end):
    first = text.index(start)
    return text[first:text.index(end, first)]


with tempfile.TemporaryDirectory(prefix='x7p-io-') as name:
    out = Path(name)
    # Keep the original functions intact, omitting unrelated BSP dependencies.
    (out / 'locks.inc').write_text(
        section(storage, 'static struct rt_mutex io_lock;', '#ifdef PKG_USING_EPD_SDCARD') +
        section(storage, 'void storage_lock(void)', 'RTM_EXPORT(storage_lock)'))
    driver = section(sdio, '#ifndef AIC_SDIO_SRAM_DMA_SMALL_SIZE', '#endif /* BSP_USING_PSRAM */')
    for function in ('readsb', 'writesb', 'writesb_msg'):
        driver += section(sdio, 'int aicwf_sdio_' + function + '(', '\n}') + '\n}\n'
    (out / 'cmd53.inc').write_text(driver)
    exe = out / 'platform_io'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined',
                    '-fno-sanitize-recover=all', '-I' + name, 'tests/mogo/platform_io.c',
                    '-o', exe], cwd=root, check=True)
    subprocess.run([exe], cwd=out, check=True)
