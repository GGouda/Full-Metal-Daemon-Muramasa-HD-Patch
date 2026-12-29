"""Apply the Issue #1 Unicode base-dir fix and v1.0.3 log banner to d3d11.dll.

Compiles d3d11_unicode_fix.c to a 100% position-independent x86 blob using Zig,
verifies zero external relocations, appends a .ufix section to the v1.0.2 d3d11.dll,
and patches the single GetModuleFileNameA call site (0x1000220a..0x10002231) while
reusing the exact 3 existing PE relocation slots (0x2210, 0x2218, 0x221f).
"""
import os
import struct
import subprocess
import sys
import hashlib
import pefile

EXPECTED_V102_SHA256 = "583DFB7859AE0FC01833C853BD3ED81D7F71D145AB01BCC2D30DBC2C9BDA5288"
OLD_BANNER = b"=== Muramasa 2K Patch (d3d11.dll proxy) attached ==="
NEW_BANNER = b"=== Muramasa HD Patch v1.0.5 (d3d11) attached ==="


def align_up(val, align):
    return (val + align - 1) & ~(align - 1)


def extract_ufix_blob(obj_path):
    data = open(obj_path, "rb").read()
    machine, nsec = struct.unpack_from("<HH", data, 0)
    assert machine == 0x14C, f"Expected x86 COFF (0x14C), got {hex(machine)}"
    sym_off, nsyms, opt_sz = struct.unpack_from("<IIH", data, 8)
    sec_off = 20 + opt_sz
    ufix_bytes = None
    ufix_sec_idx = None
    for i in range(nsec):
        off = sec_off + i * 40
        name = data[off:off + 8].rstrip(b"\x00").decode("latin1")
        vsize, va, rsize, roff, reloff, _, nrel, _, _ = struct.unpack_from("<IIIIIIHHI", data, off + 8)
        if name == ".ufix":
            assert nrel == 0, f".ufix must have 0 relocations (found {nrel})"
            ufix_bytes = data[roff:roff + rsize]
            ufix_sec_idx = i + 1
            break
    assert ufix_bytes is not None, ".ufix section not found in COFF object"

    # Find entry offset of _ResolveBaseDirW within .ufix
    strtab_off = sym_off + nsyms * 18
    entry_off = None
    idx = 0
    while idx < nsyms:
        s_off = sym_off + idx * 18
        raw_name = data[s_off:s_off + 8]
        val, secnum, typ, sclass, naux = struct.unpack_from("<IhHBB", data, s_off + 8)
        if raw_name[:4] == b"\x00\x00\x00\x00":
            so = struct.unpack_from("<I", raw_name, 4)[0]
            end = data.find(b"\x00", strtab_off + so)
            sname = data[strtab_off + so:end].decode("latin1")
        else:
            sname = raw_name.rstrip(b"\x00").decode("latin1")
        if sname in ("_ResolveBaseDirW", "ResolveBaseDirW") and secnum == ufix_sec_idx:
            entry_off = val
        idx += 1 + naux
    assert entry_off is not None, "ResolveBaseDirW symbol not found in .ufix"
    return ufix_bytes, entry_off


def patch_dll(src_dll, c_src, out_dll, obj_out):
    raw = bytearray(open(src_dll, "rb").read())
    src_hash = hashlib.sha256(raw).hexdigest().upper()
    assert src_hash == EXPECTED_V102_SHA256, f"Unexpected source DLL hash: {src_hash}"

    subprocess.run(
        [
            "zig", "cc", "-target", "x86-windows-gnu",
            "-Os", "-fno-stack-protector", "-mno-stack-arg-probe",
            "-fno-ident", "-fno-asynchronous-unwind-tables",
            "-c", c_src, "-o", obj_out,
        ],
        check=True,
    )
    blob, entry_off = extract_ufix_blob(obj_out)
    print(f"Compiled .ufix blob: {len(blob)} bytes, entry_off={hex(entry_off)}")

    pe = pefile.PE(data=bytes(raw))
    ib = pe.OPTIONAL_HEADER.ImageBase
    sec_align = pe.OPTIONAL_HEADER.SectionAlignment
    file_align = pe.OPTIONAL_HEADER.FileAlignment

    # Verify the exact 3 relocation entries in 0x220a..0x2231
    relocs_in_site = []
    for b in pe.DIRECTORY_ENTRY_BASERELOC:
        for e in b.entries:
            if 0x220A <= e.rva <= 0x2231:
                relocs_in_site.append((e.rva, e.type))
    assert relocs_in_site == [(0x2210, 3), (0x2218, 3), (0x221F, 3)], f"Unexpected relocs: {relocs_in_site}"

    # Verify original bytes at 0x1000220a..0x10002231
    site_off = pe.get_offset_from_rva(0x220A)
    expected_orig = bytes.fromhex(
        "6804010000"
        "68c5b00410"
        "6a00"
        "ff15ec8a0410"
        "6a5c"
        "68c5b00410"
        "e84ba80300"
        "83c408"
        "85c0"
        "7403"
        "c60000"
    )
    assert bytes(raw[site_off:site_off + len(expected_orig)]) == expected_orig, "Call-site bytes mismatch"

    # Patch version banner in-place
    banner_off = raw.find(OLD_BANNER)
    assert banner_off != -1, "Old banner string not found"
    assert len(NEW_BANNER) <= len(OLD_BANNER)
    raw[banner_off:banner_off + len(OLD_BANNER)] = NEW_BANNER + b"\x00" * (len(OLD_BANNER) - len(NEW_BANNER))

    # Append new .ufix section header (verify room after last section header)
    last_sec = pe.sections[-1]
    new_hdr_off = last_sec.get_file_offset() + 40
    assert raw[new_hdr_off:new_hdr_off + 40] == b"\x00" * 40, "No spare room in PE section header table"

    new_va = align_up(last_sec.VirtualAddress + max(last_sec.Misc_VirtualSize, last_sec.SizeOfRawData), sec_align)
    new_raw_off = align_up(len(raw), file_align)
    new_raw_sz = align_up(len(blob), file_align)
    new_vsz = len(blob)

    # Pad file to new_raw_off and append .ufix bytes
    if len(raw) < new_raw_off:
        raw.extend(b"\x00" * (new_raw_off - len(raw)))
    raw.extend(blob)
    raw.extend(b"\x00" * (new_raw_sz - len(blob)))

    # Write section header: .ufix (CODE | EXECUTE | READ = 0x60000020)
    sec_hdr = struct.pack(
        "<8sIIIIIIHHI",
        b".ufix\x00\x00\x00",
        new_vsz,
        new_va,
        new_raw_sz,
        new_raw_off,
        0, 0, 0, 0,
        0x60000020,
    )
    raw[new_hdr_off:new_hdr_off + 40] = sec_hdr

    # Update NumberOfSections and SizeOfImage
    e_lfanew = struct.unpack_from("<I", raw, 0x3C)[0]
    struct.pack_into("<H", raw, e_lfanew + 6, len(pe.sections) + 1)
    new_soi = align_up(new_va + new_vsz, sec_align)
    struct.pack_into("<I", raw, e_lfanew + 24 + 56, new_soi)

    # Patch call site at 0x220a..0x2231 (40 bytes) reusing exact reloc offsets 0x2210, 0x2218, 0x221f:
    # 0x220a: 5x NOP
    # 0x220f: 68 [c5 b0 04 10]       push g_BaseDir           (reloc @ 0x2210)
    # 0x2214: 2x NOP
    # 0x2216: ff 35 [f0 8a 04 10]    push [GetModuleHandleA]  (reloc @ 0x2218)
    # 0x221c: 1x NOP
    # 0x221d: ff 35 [fc 8a 04 10]    push [GetProcAddress]    (reloc @ 0x221f)
    # 0x2223: e8 [rel32]             call ResolveBaseDirW     (no reloc)
    # 0x2228: 83 c4 0c               add esp, 12
    # 0x222b: 7x NOP
    target_rva = new_va + entry_off
    rel32 = target_rva - (0x2223 + 5)
    patched_site = (
        b"\x90" * 5
        + b"\x68" + struct.pack("<I", ib + 0x4B0C5)
        + b"\x90" * 2
        + b"\xff\x35" + struct.pack("<I", ib + 0x48AF0)
        + b"\x90"
        + b"\xff\x35" + struct.pack("<I", ib + 0x48AFC)
        + b"\xe8" + struct.pack("<i", rel32)
        + b"\x83\xc4\x0c"
        + b"\x90" * 7
    )
    assert len(patched_site) == len(expected_orig), f"Site length mismatch: {len(patched_site)}"
    raw[site_off:site_off + len(patched_site)] = patched_site

    # Issue #2 fix: when monitor < 2560x1440 (at 0x10007be1), clamp cfg->width/height
    # ([edi+0x38]=esi, [edi+0x3c]=eax) to match the Borderless2K window 1:1 so menu hitboxes align.
    clamp_site_rva = 0x7BE1
    clamp_site_off = pe.get_offset_from_rva(clamp_site_rva)
    expected_clamp_orig = bytes.fromhex("8b4df0833901751f")
    assert bytes(raw[clamp_site_off:clamp_site_off + len(expected_clamp_orig)]) == expected_clamp_orig, (
        "Issue #2 clamp site bytes mismatch"
    )
    clamp_stub_rva = new_va + len(blob)
    clamp_stub_off = new_raw_off + len(blob)
    # 85 f6          test esi, esi
    # 7e 0b          jle +11
    # 85 c0          test eax, eax
    # 7e 07          jle +7
    # 89 77 38       mov [edi+0x38], esi
    # 89 47 3c       mov [edi+0x3c], eax
    # 8b 4d f0       mov ecx, [ebp-0x10]
    # 83 39 01       cmp dword ptr [ecx], 1
    # 75 xx          jne 0x10007c08 (rel8 won't reach; use 0f 85 rel32)
    # e9 rel32       jmp 0x10007be9
    # Wait: use explicit 32-bit relative jumps for both targets.
    clamp_prefix = bytes.fromhex("85f67e0a85c07e0689773889473c8b4df0833901")
    jne_disp = 0x7C08 - (clamp_stub_rva + len(clamp_prefix) + 6)
    jmp_disp = 0x7BE9 - (clamp_stub_rva + len(clamp_prefix) + 6 + 5)
    clamp_stub = clamp_prefix + b"\x0f\x85" + struct.pack("<i", jne_disp) + b"\xe9" + struct.pack("<i", jmp_disp)
    assert len(blob) + len(clamp_stub) <= new_raw_sz, "Clamp stub does not fit in .ufix padding"
    raw[clamp_stub_off:clamp_stub_off + len(clamp_stub)] = clamp_stub
    new_vsz = len(blob) + len(clamp_stub)
    struct.pack_into("<I", raw, new_hdr_off + 8, new_vsz)

    clamp_jmp_rel32 = clamp_stub_rva - (clamp_site_rva + 5)
    patched_clamp_site = b"\xe9" + struct.pack("<i", clamp_jmp_rel32) + b"\x90\x90\x90"
    assert len(patched_clamp_site) == len(expected_clamp_orig)
    raw[clamp_site_off:clamp_site_off + len(patched_clamp_site)] = patched_clamp_site

    # Recompute PE checksum
    pe_out = pefile.PE(data=bytes(raw))
    cksum = pe_out.generate_checksum()
    struct.pack_into("<I", raw, e_lfanew + 24 + 64, cksum)

    with open(out_dll, "wb") as f:
        f.write(raw)
    out_hash = hashlib.sha256(raw).hexdigest().upper()
    print(f"Wrote {out_dll} ({len(raw)} bytes), SHA-256={out_hash}, CheckSum={hex(cksum)}")


if __name__ == "__main__":
    if len(sys.argv) != 5:
        print("Usage: patch_d3d11.py <v102_d3d11.dll> <d3d11_unicode_fix.c> <out_d3d11.dll> <tmp.obj>")
        sys.exit(1)
    patch_dll(sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4])
