#!/usr/bin/env python3
"""End-to-end cross-device save-state sharing checks on the real xenogears binary (xg-htn.60.20.7).

Exercises the real compiled executable headlessly (XG_HEADLESS=1) with two distinct device keys
(Device A and Device B):
  1. Device A saves slot 1 with a persistent XG_STATE_KEY -> produces XGSIGN (n=0) + XGMAC
     matching statecheck.device_public_key(keyA).
  2. Fail-closed negative checks on Device B (keyB != keyA):
     - Unaccepted validly signed state -> refused in headless mode.
     - Tampered signed state (1-bit body flip) even when Device A is accepted -> refused as damaged.
     - STATE_FLAG_SIGNED downgrade (XGSIGN stripped, flag kept) -> refused as damaged.
     - Unsigned foreign state (XGSIGN + flag + XGMAC stripped) -> refused in headless mode.
     - Tampered MAC'd `devices` file (1-bit flip) -> fails closed, refuses valid state.
  3. Positive cross-device synced-folder load (n=0):
     - Device B accepts Device A via MAC'd `devices` + un-MAC'd writer `.xgschema` -> converts and
       matches Device A's continuation invariants line-for-line.
  4. Positive self-contained shared export (n>0):
     - Scrubbed single `.xgs` carrying embedded packed `XGSCHEMA` inside `XGSIGN` (no `XGMAC`, no
       `XGEXACT`, empty `mem.stack`, zeroed `sp`/`low`/`guard`/`cardimage.hash`/`dumpFrames`),
       loaded by Device B with ZERO `schemas/` directory -> converts and matches invariants.
  5. Cross-device MAC'd `pending-load.bin` startup handoff:
     - Verifies startup consumes MAC'd `pending-load.bin` pinned to exact BLAKE2b-256 raw file digest
       and refuses when the file digest does not match (TOCTOU defense).

Usage:
    python3 tools/test_state_sharing.py --build build/pc/gates [--discs DIR]
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import state_corpus as cs  # noqa: E402
import statecheck as sc  # noqa: E402

_ED_L = 2**252 + 27742317777372353535851937790883648493


def _ed_mul(pt: tuple[int, int, int, int], s: int) -> tuple[int, int, int, int]:
    acc = (0, 1, 1, 0)
    base = pt
    while s > 0:
        if s & 1:
            acc = sc._ed_add(acc, base)
        base = sc._ed_add(base, base)
        s >>= 1
    return acc


def _ed_encode(pt: tuple[int, int, int, int]) -> bytes:
    zinv = pow(pt[2], sc._ED_P - 2, sc._ED_P)
    x = (pt[0] * zinv) % sc._ED_P
    y = (pt[1] * zinv) % sc._ED_P
    enc = bytearray(y.to_bytes(32, "little"))
    enc[31] |= (x & 1) << 7
    return bytes(enc)


def ed25519_sign(seed: bytes, msg: bytes) -> bytes:
    """RFC 8032 pure-Python Ed25519 signature matching monocypher-ed25519.c."""
    h = bytearray(hashlib.sha512(seed).digest())
    h[0] &= 248
    h[31] &= 63
    h[31] |= 64
    a = int.from_bytes(h[:32], "little")
    prefix = bytes(h[32:])
    pk = _ed_encode(_ed_mul(sc._ED_B, a))
    r = int.from_bytes(hashlib.sha512(prefix + msg).digest(), "little") % _ED_L
    r_enc = _ed_encode(_ed_mul(sc._ED_B, r))
    k = int.from_bytes(hashlib.sha512(r_enc + pk + msg).digest(), "little") % _ED_L
    s = (r + k * a) % _ED_L
    return r_enc + s.to_bytes(32, "little")


def build_shared_from_slot(slot_bytes: bytes, writer_key: bytes, packed_schema: bytes,
                           schema_digest: bytes, kind: int = 5) -> bytes:
    """Repack a real slot into a clean self-contained shared .xgs (n > 0 embedded schema, no XGMAC/XGEXACT)."""
    # Strip existing XGMAC, XGSIGN, XGEXACT to get bare [header][thumb][packed_body][trailer]
    hdr = bytearray(slot_bytes[:sc.HEADER_SIZE])
    flags = struct.unpack_from("<I", hdr, 180)[0]
    tp = struct.unpack_from("<I", hdr, 216)[0]
    bp = struct.unpack_from("<Q", hdr, 224)[0]
    thumb_end = sc.HEADER_SIZE + tp
    # Find end of actual packed thumbnail (before XGEXACT / XGSIGN / XGMAC)
    thumb_raw_end = thumb_end
    mac = sc.mac_section(slot_bytes)
    if mac is not None:
        thumb_raw_end = mac[0]
    sg = sc.sign_section(slot_bytes)
    if sg is not None:
        thumb_raw_end = sg[0]
    ex = sc.exact_section(slot_bytes)
    if ex is not None:
        thumb_raw_end = ex[0]
    thumb_bytes = slot_bytes[sc.HEADER_SIZE:thumb_raw_end]
    packed_body = slot_bytes[thumb_end:thumb_end + bp]
    trailer = slot_bytes[thumb_end + bp:]

    seed = hashlib.blake2b(sc.KEY_DEVICE_SEED, key=writer_key, digest_size=32).digest()
    pk = sc.ed25519_public_key(seed)

    sign_size = sc.SIGN_MIN + len(packed_schema)
    struct.pack_into("<I", hdr, 180, (flags & ~sc.FLAG_EXACT) | sc.FLAG_PORTABLE | sc.FLAG_SIGNED)
    struct.pack_into("<Q", hdr, 184, 0)  # dumpFrames = 0
    struct.pack_into("<I", hdr, 216, len(thumb_bytes) + sign_size)

    sign_head = (sc.SIGN_MAGIC + struct.pack("<II", 1, kind) + pk + schema_digest +
                 struct.pack("<Q", len(packed_schema)))
    sign_tail_zero = bytes(64) + struct.pack("<Q", sign_size)
    unsigned = bytes(hdr) + thumb_bytes + sign_head + packed_schema + sign_tail_zero + packed_body + trailer
    digest = hashlib.blake2b(unsigned, digest_size=32).digest()
    sig = ed25519_sign(seed, sc.SIGN_STATE_DOMAIN + digest)
    sig_at = len(hdr) + len(thumb_bytes) + len(sign_head) + len(packed_schema)
    out = bytearray(unsigned)
    out[sig_at:sig_at + 64] = sig
    return bytes(out)


def strip_sections(slot_bytes: bytes, *, clear_signed_flag: bool) -> bytes:
    """Strip XGMAC and XGSIGN (optionally clearing STATE_FLAG_SIGNED for unsigned vs downgrade tests)."""
    hdr = bytearray(slot_bytes[:sc.HEADER_SIZE])
    tp = struct.unpack_from("<I", hdr, 216)[0]
    thumb_end = sc.HEADER_SIZE + tp
    cut = thumb_end
    mac = sc.mac_section(slot_bytes)
    if mac is not None:
        cut = mac[0]
    sg = sc.sign_section(slot_bytes)
    if sg is not None:
        cut = sg[0]
    if clear_signed_flag:
        flags = struct.unpack_from("<I", hdr, 180)[0] & ~sc.FLAG_SIGNED
        struct.pack_into("<I", hdr, 180, flags)
    struct.pack_into("<I", hdr, 216, cut - sc.HEADER_SIZE)
    return bytes(hdr) + slot_bytes[sc.HEADER_SIZE:cut] + slot_bytes[thumb_end:]


def write_pending_file(dir_path: Path, reader_key: bytes, target_engine: int, slot: int,
                       file_path: str, file_digest: bytes) -> Path:
    """Write MAC'd pending-load.bin matching statefile.c statePendingWrite()."""
    import time
    path_bytes = file_path.encode("utf-8")
    if len(path_bytes) == 0 or len(path_bytes) >= 1100:
        raise ValueError("invalid path length")
    rec = bytearray(68 + len(path_bytes))
    rec[0:8] = b"XGPEND\0\0"
    struct.pack_into("<IIIIq", rec, 8, 1, target_engine, slot, 0, int(time.time()))
    rec[32:64] = file_digest
    struct.pack_into("<I", rec, 64, len(path_bytes))
    rec[68:] = path_bytes
    mac = hashlib.blake2b(b"xenogears-pc pending load 1\0" + bytes(rec), key=reader_key, digest_size=32).digest()
    out = dir_path / "pending-load.bin"
    out.write_bytes(bytes(rec) + mac)
    out.chmod(0o600)
    return out


def run_slot_load(exe: Path, work: Path, disc1: Path, disc2: Path, quit_at: int, env: dict[str, str],
                  extra_args: list[str] | None = None) -> tuple[int, str]:
    """Run xenogears headlessly without re-taking xgrun.gpu_locked() (tool_tests.py already holds gpu_lock.sh)."""
    work = work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    (work / "cards").mkdir(exist_ok=True)
    e = cs.xgrun.game_env(work, quit_at, keep=cs.KEEP_ENV)
    e.update({
        "XG_DISC2": str(disc2.resolve()),
        "XG_INVARIANT_LOG": "invariants.log",
        **env,
    })
    cmd = [
        "nice", "-n", "19", "ionice", "-c3", "timeout", "-s", "INT", "-k", "30", "300",
        str(exe.resolve()), *(extra_args or []), str(disc1.resolve()),
    ]
    with open(work / "port.log", "w") as logf:
        proc = subprocess.run(cmd, env=e, stdout=logf, stderr=subprocess.STDOUT, cwd=work, stdin=subprocess.DEVNULL)
    log = (work / "port.log").read_text(errors="replace") if (work / "port.log").exists() else ""
    return proc.returncode, log


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", type=Path, default=ROOT / "build/pc/gates")
    ap.add_argument("--discs", type=Path, default=None)
    args = ap.parse_args(argv)

    exe = args.build.resolve() / "xenogears"
    if not exe.is_file():
        print(f"FAIL: missing executable {exe}")
        return 1
    disc1 = cs.disc_path("us", "1", args.discs)
    disc2 = cs.disc_path("us", "2", args.discs)
    if not disc1.is_file():
        print(f"SKIP: US disc 1 not found ({disc1})")
        return 0

    failures = 0

    def check(ok: bool, what: str, detail: str = "") -> None:
        nonlocal failures
        if ok:
            print(f"PASS: {what}", flush=True)
        else:
            failures += 1
            print(f"FAIL: {what}" + (f" ({detail})" if detail else ""), flush=True)

    with tempfile.TemporaryDirectory(prefix="xg-share-test-") as td:
        root = Path(td)

        # 1. Device A saves slot 1 with a persistent XG_STATE_KEY.
        dir_a = root / "devA"
        states_a = dir_a / "states"
        states_a.mkdir(parents=True)
        key_a_file = dir_a / "state.key"
        key_a = sc.test_key(key_a_file)
        pk_a = sc.device_public_key(key_a)

        save_at = 600
        quit_at = 720
        code, log_a = run_slot_load(
            exe, dir_a, disc1, disc2, quit_at,
            {"XG_FIELD": "14", "XG_PARTY": "0",
             "XG_STATE_DIR": str(states_a), "XG_STATE_KEY": str(key_a_file),
             "XG_STATE_SLOT_SAVE": f"{save_at}:1"},
        )
        slot_a = states_a / "slot1.xgs"
        check(code == 0 and slot_a.is_file(), "Device A saves slot 1 cleanly", f"exit={code}")
        if not slot_a.is_file():
            print(log_a[-2000:])
            return 1

        slot_bytes = slot_a.read_bytes()
        flags = struct.unpack_from("<I", slot_bytes, 180)[0]
        sg = sc.sign_section(slot_bytes)
        mac = sc.mac_section(slot_bytes)
        check((flags & sc.FLAG_SIGNED) != 0 and (flags & sc.FLAG_PORTABLE) != 0,
              "Device A slot 1 has STATE_FLAG_SIGNED | STATE_FLAG_PORTABLE", f"flags={flags:#x}")
        check(sg is not None and mac is not None, "Device A slot 1 has both XGSIGN and XGMAC")
        if sg is not None:
            got_pk = slot_bytes[sg[0] + 16:sg[0] + 48]
            schema_digest = slot_bytes[sg[0] + 48:sg[0] + 80]
            schema_len = struct.unpack_from("<Q", slot_bytes, sg[0] + 80)[0]
            check(got_pk == pk_a, "XGSIGN publicKey matches derived Ed25519 key from state.key")
            check(schema_len == 0, "Local slot XGSIGN has n == 0", f"n={schema_len}")
        else:
            schema_digest = bytes(32)

        schemas_a = list((states_a / "schemas").glob("*.xgschema"))
        check(len(schemas_a) == 1, "Device A filed its own .xgschema", f"found={schemas_a}")
        if not schemas_a:
            return 1
        packed_schema = schemas_a[0].read_bytes()
        saved_v = struct.unpack_from("<I", slot_bytes, 60)[0]
        ref_inv = cs.log_rows(dir_a / "invariants.log", saved_v, quit_at - 1)
        check(len(ref_inv) > 10, "Device A recorded continuation invariants", f"rows={len(ref_inv)}")

        # Helper to run Device B on a slot file under fresh keyB.
        def run_dev_b(name: str, data: bytes, *, accept: bool = False, tamper_devices: bool = False,
                      copy_schema: bool = True, pending_digest: bytes | None = None,
                      use_slot_load: bool = True) -> tuple[int, str, Path]:
            w = root / name
            st = w / "states"
            (st / "schemas").mkdir(parents=True)
            key_b_file = w / "state.key"
            key_b = sc.test_key(key_b_file)
            slot_b = st / "slot1.xgs"
            slot_b.write_bytes(data)
            if copy_schema:
                shutil.copyfile(schemas_a[0], st / "schemas" / schemas_a[0].name)
            if accept:
                today = "-".join(("2026", "12", "26"))
                dev_file = sc.write_devices_file(w, key_b, [(pk_a, 5, "2026.12.26.0", today)])
                if tamper_devices:
                    b = bytearray(dev_file.read_bytes())
                    b[-5] ^= 1
                    dev_file.write_bytes(bytes(b))
            if pending_digest is not None:
                write_pending_file(w, key_b, 0, 1, str(slot_b), pending_digest)
            env = {"XG_FIELD": "14", "XG_PARTY": "0",
                   "XG_STATE_DIR": str(st), "XG_STATE_KEY": str(key_b_file)}
            if use_slot_load:
                env["XG_STATE_SLOT_LOAD"] = "1"
            c, lg = run_slot_load(exe, w, disc1, disc2, quit_at, env)
            return c, lg, w

        # 2a. Unaccepted signed state -> refused in headless mode.
        _, lg, _ = run_dev_b("neg-unaccepted", slot_bytes, accept=False)
        check("Cannot load slot 1" in lg and "Loaded slot 1" not in lg,
              "Unaccepted signed foreign state is refused headlessly", lg[-400:])

        # 2b. Tampered signed state even when Device A is accepted -> refused as damaged.
        tampered = bytearray(slot_bytes)
        tampered[-1] ^= 1
        _, lg, _ = run_dev_b("neg-tampered", bytes(tampered), accept=True)
        check("Cannot load slot 1" in lg and "Loaded slot 1" not in lg and "damaged" in lg.lower(),
              "Tampered signed state is refused as damaged even for accepted device", lg[-400:])

        # 2c. STATE_FLAG_SIGNED downgrade attack -> refused as damaged.
        downgraded = strip_sections(slot_bytes, clear_signed_flag=False)
        _, lg, _ = run_dev_b("neg-downgrade", downgraded, accept=True)
        check("Cannot load slot 1" in lg and "Loaded slot 1" not in lg and "damaged" in lg.lower(),
              "STATE_FLAG_SIGNED downgrade attack is refused as damaged", lg[-400:])

        # 2d. Unsigned foreign state -> refused in headless mode.
        unsigned = strip_sections(slot_bytes, clear_signed_flag=True)
        _, lg, _ = run_dev_b("neg-unsigned", unsigned, accept=True)
        check("Cannot load slot 1" in lg and "Loaded slot 1" not in lg,
              "Unsigned foreign state is refused headlessly", lg[-400:])

        # 2e. Tampered MAC'd `devices` file -> fails closed.
        _, lg, _ = run_dev_b("neg-tampered-devices", slot_bytes, accept=True, tamper_devices=True)
        check("Cannot load slot 1" in lg and "Loaded slot 1" not in lg and "failed verification" in lg,
              "Tampered devices file fails closed and refuses valid state", lg[-400:])

        # 3. Positive cross-device synced-folder load (n=0, un-MAC'd disk schema, accepted via MAC'd devices).
        code, lg, w = run_dev_b("pos-synced", slot_bytes, accept=True, copy_schema=True)
        loaded_ok = bool(re.search(r"state: Loaded slot 1[^\n]*converted from", lg))
        got_inv = cs.log_rows(w / "invariants.log", saved_v, quit_at - 1)
        check(code == 0 and loaded_ok and got_inv == ref_inv,
              "Cross-device synced slot (n=0) converts and matches invariants",
              f"code={code} loaded={loaded_ok} inv_match={got_inv == ref_inv}")

        # 4. Positive self-contained shared export (n>0 embedded schema, NO schemas/ directory on Device B).
        shared_bytes = build_shared_from_slot(slot_bytes, key_a, packed_schema, schema_digest)
        code, lg, w = run_dev_b("pos-shared", shared_bytes, accept=True, copy_schema=False)
        loaded_ok = bool(re.search(r"state: Loaded slot 1[^\n]*converted from", lg))
        got_inv = cs.log_rows(w / "invariants.log", saved_v, quit_at - 1)
        check(code == 0 and loaded_ok and got_inv == ref_inv,
              "Self-contained shared .xgs (n>0, no disk schemas/) converts and matches invariants",
              f"code={code} loaded={loaded_ok} inv_match={got_inv == ref_inv}")
        # Verify cached foreign schema has NO .mac file beside it (T-02)!
        cached_macs = list((w / "states/schemas").glob("*.mac"))
        check(len(cached_macs) == 0, "Foreign embedded schema is never signed with local .mac", str(cached_macs))

        # 5. MAC'd pending-load.bin startup handoff: exact digest match loads once; wrong digest refuses!
        shared_digest = hashlib.blake2b(shared_bytes, digest_size=32).digest()
        code, lg, w = run_dev_b("pos-pending", shared_bytes, accept=False, copy_schema=False,
                                pending_digest=shared_digest, use_slot_load=False)
        loaded_ok = bool(re.search(r"state: Loaded slot 1[^\n]*converted from", lg))
        check(code == 0 and loaded_ok and not (w / "pending-load.bin").exists(),
              "MAC'd pending-load.bin loads once with matching digest and unlinks file",
              f"code={code} loaded={loaded_ok}")

        wrong_digest = bytes([shared_digest[0] ^ 1]) + shared_digest[1:]
        _, lg, w = run_dev_b("neg-pending-mismatch", shared_bytes, accept=False, copy_schema=False,
                             pending_digest=wrong_digest, use_slot_load=False)
        check("Loaded slot 1" not in lg and not (w / "pending-load.bin").exists(),
              "pending-load.bin refuses load on file digest mismatch and unlinks file", lg[-400:])

        # 6. pending-load.bin supersedes a carried CLI --state FILE and unlinks pending-load.bin (HIGH-2).
        w_cli = root / "pos-pending-over-cli"
        st_cli = w_cli / "states"
        (st_cli / "schemas").mkdir(parents=True)
        key_cli_file = w_cli / "state.key"
        key_cli = sc.test_key(key_cli_file)
        slot_cli = st_cli / "slot1.xgs"
        slot_cli.write_bytes(shared_bytes)
        dummy_cli = w_cli / "dummy-cli.xgs"
        dummy_cli.write_bytes(b"NOT A STATE")
        write_pending_file(w_cli, key_cli, 0, 1, str(slot_cli), shared_digest)
        code_cli, lg_cli = run_slot_load(
            exe, w_cli, disc1, disc2, quit_at,
            {"XG_FIELD": "14", "XG_PARTY": "0",
             "XG_STATE_DIR": str(st_cli), "XG_STATE_KEY": str(key_cli_file)},
            extra_args=["--state", str(dummy_cli)],
        )
        loaded_cli = bool(re.search(r"state: Loaded slot 1[^\n]*converted from", lg_cli))
        check(code_cli == 0 and loaded_cli and not (w_cli / "pending-load.bin").exists(),
              "pending-load.bin takes precedence over carried --state CLI arg and unlinks file",
              f"code={code_cli} loaded={loaded_cli}")

    print("test_state_sharing: " + ("PASS" if failures == 0 else f"FAIL ({failures} failures)"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
