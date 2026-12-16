"""Optional host-only Arm astcenc adapter. No encoder code ships in the player."""
import ctypes
import hashlib
import os
from pathlib import Path
import platform
import struct
import subprocess
import tempfile
import zlib
from concurrent.futures import ThreadPoolExecutor
from contextlib import nullcontext
from prepare_content import ASTC_4X4, read_directory

ROOT = Path(__file__).resolve().parents[1]
VERSION = '5.3.0'
SHA256 = '6bd248f460b90576f90a5499c0f6b8d785b3af3837bcab82607d9a3b5bba77e2'


def encoder(tmp):
    work = ROOT / 'work/astc'
    work.mkdir(parents=True, exist_ok=True)
    source = work / f'astc-encoder-{VERSION}'
    build = work / f'build-{VERSION}'
    isa = 'neon' if platform.machine() in ('arm64', 'aarch64') else 'sse2'
    lib = build / f'Source/libastcenc-{isa}-static.a'
    if not lib.is_file():
        archive = work / f'arm-{VERSION}.tar.gz'
        if not archive.exists():
            url = f'https://codeload.github.com/ARM-software/astc-encoder/tar.gz/refs/tags/{VERSION}'
            with tempfile.TemporaryDirectory(dir=work) as folder:
                download = Path(folder)/'archive'
                subprocess.run(['curl', '-fsSL', '--retry', '2', url, '-o', download], check=True)
                if hashlib.sha256(download.read_bytes()).hexdigest() != SHA256:
                    raise ValueError('Unexpected astcenc archive digest')
                download.replace(archive)
        if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
            raise ValueError(f'Bad astcenc archive: {archive}')
        subprocess.run(['tar', '-xzf', archive, '-C', work], check=True)
        subprocess.run(['cmake', '-S', source, '-B', build, '-DASTCENC_UNIVERSAL_BUILD=OFF',
                        '-DASTCENC_CLI=OFF', '-DASTCENC_WERROR=OFF', '-DCMAKE_POSITION_INDEPENDENT_CODE=ON',
                        f'-DASTCENC_ISA_{isa.upper()}=ON', '-DCMAKE_BUILD_TYPE=Release'], check=True)
        subprocess.run(['cmake', '--build', build, '-j', '8'], check=True)
    helper = tmp/'encode.so'
    subprocess.run(['clang++', '-std=c++17', '-O3', '-shared', '-fPIC', '-I', source/'Source',
                    ROOT/'scripts/asset_astc.cpp', lib, '-o', helper], check=True)
    encode = ctypes.CDLL(str(helper.resolve())).encode_astc
    encode.argtypes = [ctypes.c_uint]*3 + [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t]
    encode.restype = ctypes.c_int
    return encode


def cook(game, descriptors, tmp, output):
    # Only final, non-overridden FTX2 paths. Identical DDS files share one chain.
    unique = {data[44:76]: data for data in descriptors}
    if not unique:
        return
    encode = None

    def convert(item):
        sha, data = item
        mode, w, h, count, length, _, flags, offset, stored, raw = struct.unpack_from('<10I', data, 4)
        with (game/data[76+length:].decode('utf8')).open('rb') as f:
            f.seek(offset)
            blob = f.read(stored)
        if flags:
            blob = zlib.decompressobj().decompress(blob, raw+1)
        if len(blob) != raw or hashlib.sha256(blob).digest() != sha:
            raise ValueError('BFS changed during ASTC build')
        key = (mode, w, h, sha)
        encoded = bytearray()
        pos = 128
        for _ in range(count):
            size = ((w+3)//4)*((h+3)//4)*16
            n = size//2 if mode == 1 else size
            dst = ctypes.create_string_buffer(size)
            if encode(mode, w, h, blob[pos:pos+n], n, dst, size):
                raise ValueError(f'ASTC encoding failed for {w}x{h}')
            encoded.extend(dst.raw)
            pos += n
            w, h = max(1, w//2), max(1, h//2)
        return key, encoded

    # Limit outstanding chains while keeping pack order reproducible.
    jobs = list(unique.items())
    print(f'Preparing {len(jobs)} ASTC 4x4 chains', flush=True)
    reused = 0
    with (output.open('rb') if output.is_file() else nullcontext()) as previous, \
            ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 1)) as pool:
        try:
            entries = read_directory(previous) if previous else {}
        except ValueError:
            entries = {}
        for i in range(0, len(jobs), 32):
            batch = []
            for sha, data in jobs[i:i+32]:
                mode, w, h = struct.unpack_from('<3I', data, 4)
                raw, = struct.unpack_from('<I', data, 40)
                key = (mode, w, h, sha)
                entry = entries.get((ASTC_4X4, *key))
                if entry and entry[1] == (raw-128)*(2 if mode == 1 else 1):
                    offset, size, checksum = entry
                    previous.seek(offset)
                    payload = previous.read(size)
                    if len(payload) == size and hashlib.sha256(payload).digest() == checksum:
                        reused += 1
                        batch.append((key, payload))
                        continue
                if encode is None:
                    encode = encoder(tmp)
                batch.append(pool.submit(convert, (sha, data)))
            for job in batch:
                yield job if isinstance(job, tuple) else job.result()
            if i % 256 == 0:
                print(f'ASTC {min(i+32, len(jobs))}/{len(jobs)}', flush=True)
    print(f'Reused {reused} ASTC chains', flush=True)
