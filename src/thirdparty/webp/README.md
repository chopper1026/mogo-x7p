# Static WebP decoding

The portable decoder subset in `libwebp/` is copied unchanged from
Mogo E4P `a6d27bd`, `components/webp_decoder/libwebp`. It comes from
[libwebp 1.6.0](https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz)
(upstream archive SHA-256 recorded by E4P
`e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564`).
See [COPYING](libwebp/COPYING), [PATENTS](libwebp/PATENTS) and
[AUTHORS](libwebp/AUTHORS).

X7pro uses the C decoder without SIMD or worker threads. Both builds use
`webp_alloc.h` to route allocations through the device memory adapter.
The glue code outside `libwebp/` is GPL-3.0-only.
