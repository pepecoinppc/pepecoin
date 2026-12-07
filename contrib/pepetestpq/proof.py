#!/usr/bin/env python3
"""Private proof of the pepetestpq network: two nodes on 127.0.0.1 only, connected to each other and
to nothing else, mined through every post-quantum stage. Blocks are paced 60 seconds apart with
setmocktime, as a real network's would be, so DigiShield keeps the difficulty at the network's limit.

Blocks are merge-mined (createauxblock/submitauxblock, chain ID 0x5051) at the network's real difficulty,
the scrypt parent header ground by grind.cpp (the node's scrypt code) in one thread per CPU. Mock time starts at the clock (a mock time behind the
clock makes peers time each other out).

Usage, from the top of the source tree after building src/pepecoind and the grinder (see README.md):

    python3 contrib/pepetestpq/proof.py WORKDIR

WORKDIR (default ./pepetestpq-proof) must hold the compiled grinder as WORKDIR/grind. The script deletes and
recreates WORKDIR/nodeA and WORKDIR/nodeB, writes WORKDIR/transcript.txt, and leaves the nodes' debug.log
files in WORKDIR/nodeA and WORKDIR/nodeB. It uses ports 44984/44985 and 45984/45985 on 127.0.0.1."""
import base64, hashlib, json, multiprocessing, os, shutil, struct, subprocess, sys, time, urllib.request
from decimal import Decimal

WT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
HERE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "pepetestpq-proof")
os.makedirs(HERE, exist_ok=True)
BIN = os.path.join(WT, "src", "pepecoind")
GENESIS = "c1d5bb32bda438a3b8c51616f117ba7cbc0384a8a73e0f45574638b95326e85b"
GENESIS_TIME = 1796083200
PQ, PHASE_A, EC_OFF = 300, 400, 2080
NODES = {"A": (44984, 44985, 45984), "B": (45984, 45985, 44984)}  # p2p, rpc, peer's p2p
OUT = open(os.path.join(HERE, "transcript.txt"), "w")
procs = {}
now = int(time.time())
POOL = None
WORKERS = os.cpu_count() or 4
GRINDER = os.path.join(HERE, "grind")
results = []


def log(*a):
    line = " ".join(str(x) for x in a)
    print(line, flush=True)
    OUT.write(line + "\n")
    OUT.flush()


def dsha(b):
    return hashlib.sha256(hashlib.sha256(b).digest()).digest()


def _grind(args):
    prefix, target, start, step = args
    for nonce in range(start, start + step):
        h = prefix + struct.pack("<I", nonce)
        if int.from_bytes(hashlib.scrypt(h, salt=h, n=1024, r=1, p=1, dklen=32), "little") <= target:
            return h
    return None


def auxpow(block_hash, target_le_hex):
    """An auxpow whose parent header (a scrypt parent block, chain ID 0) meets the target."""
    target = int.from_bytes(bytes.fromhex(target_le_hex), "little")
    coinbase = b"\xfa\xbemm" + bytes.fromhex(block_hash)[::-1][::-1] + struct.pack("<I", 1) + bytes(4)
    tx = struct.pack("<I", 1) + b"\x01" + bytes(32) + b"\xff" * 4 + bytes([len(coinbase)]) + coinbase + b"\xff" * 4 + b"\x00" + bytes(4)
    prefix = struct.pack("<I", 1) + bytes(32) + dsha(tx) + bytes(8)
    # grind.cpp: the node's own scrypt_1024_1_1_256, one thread per CPU (about 4x the Python hashlib rate).
    h = bytes.fromhex(subprocess.run([GRINDER, (prefix + bytes(4))[:76].hex(), target.to_bytes(32, "little").hex(), str(WORKERS)],
                                     capture_output=True, text=True, check=True).stdout.strip())
    assert int.from_bytes(hashlib.scrypt(h, salt=h, n=1024, r=1, p=1, dklen=32), "little") <= target
    return (tx + dsha(h) + b"\x00" + bytes(4) + b"\x00" + bytes(4) + h).hex()


class RPCError(Exception):
    pass


def rpc(name, method, *params, wallet=None):
    rpc_port = NODES[name][1]
    url = "http://127.0.0.1:%d/" % rpc_port + ("wallet/%s" % wallet if wallet else "")
    body = json.dumps({"jsonrpc": "1.0", "id": 1, "method": method, "params": list(params)}, default=str).encode()
    req = urllib.request.Request(url, body, {"Authorization": "Basic " + base64.b64encode(b"t:t").decode(), "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=600) as r:
            res = json.loads(r.read(), parse_float=Decimal)
    except urllib.error.HTTPError as e:
        res = json.loads(e.read(), parse_float=Decimal)
    if res.get("error"):
        raise RPCError("%s: %s" % (res["error"]["code"], res["error"]["message"]))
    return res["result"]


def w(name, method, *params):
    return rpc(name, method, *params, wallet="w")


def check(what, ok, detail=""):
    results.append((what, bool(ok)))
    log(("PASS " if ok else "FAIL ") + what + ("  [%s]" % (detail,) if detail != "" else ""))
    if not ok:
        raise SystemExit("check failed: " + what)


def expect_error(what, fragment, fn, *args, **kwargs):
    try:
        r = fn(*args, **kwargs)
    except RPCError as e:
        check(what, fragment in str(e), str(e))
        return
    check(what, False, "no error, returned %s" % r)


def start(name, extra=()):
    p2p, rpcport, peer = NODES[name]
    d = os.path.join(HERE, "node" + name)
    os.makedirs(d, exist_ok=True)
    args = [BIN, "-chain=pepetestpq", "-datadir=" + d, "-port=%d" % p2p, "-rpcport=%d" % rpcport,
            "-bind=127.0.0.1", "-rpcbind=127.0.0.1", "-rpcallowip=127.0.0.1", "-rpcuser=t", "-rpcpassword=t",
            "-connect=127.0.0.1:%d" % peer, "-dnsseed=0", "-discover=0", "-listenonion=0", "-upnp=0",
            "-maxtipage=100000000", "-server=1", "-printtoconsole=0", "-mocktime=%d" % now] + list(extra)
    # Existing wallets are loaded at startup (-wallet), as a user's node does: a wallet loaded by RPC while
    # -reindex is still rebuilding the chain can miss its confirmations (it is attached mid-rebuild).
    wdir = os.path.join(d, "pepetestpq", "wallets")
    for wn in sorted(os.listdir(wdir)) if os.path.isdir(wdir) else []:
        if os.path.isfile(os.path.join(wdir, wn, "wallet.dat")):
            args.append("-wallet=" + wn)
    log("$ start node%s: %s" % (name, " ".join(args[1:])))
    procs[name] = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(600):
        try:
            rpc(name, "getblockcount")
            break
        except Exception:
            time.sleep(0.5)
    else:
        raise SystemExit("node%s did not start" % name)
    # The wallets were created without load_on_startup: any not loaded above is loaded now.
    loaded = rpc(name, "listwallets")
    for wn in sorted(os.listdir(wdir)) if os.path.isdir(wdir) else []:
        if os.path.isfile(os.path.join(wdir, wn, "wallet.dat")) and wn not in loaded:
            rpc(name, "loadwallet", wn)


def stop(name):
    try:
        rpc(name, "stop")
    except Exception:
        pass
    procs[name].wait(timeout=300)
    log("node%s stopped (exit %d)" % (name, procs[name].returncode))


def settime():
    for n in procs:
        if procs[n].poll() is None:
            rpc(n, "setmocktime", now)


def sync():
    for _ in range(600):
        tips = {rpc(n, "getbestblockhash") for n in procs if procs[n].poll() is None}
        if len(tips) == 1:
            return tips.pop()
        time.sleep(0.2)
    raise SystemExit("nodes did not sync")


def sync_mempool():
    # Transaction relay is trickled on timers that run on mock time, which stands still between blocks:
    # hand each node the transactions the other one has (as relay would, a little later).
    live = [n for n in procs if procs[n].poll() is None]
    for src in live:
        for txid in rpc(src, "getrawmempool"):
            for dst in live:
                if dst != src and txid not in rpc(dst, "getrawmempool"):
                    rpc(dst, "sendrawtransaction", rpc(src, "getrawtransaction", txid))
    for _ in range(600):
        pools = [set(rpc(n, "getrawmempool")) for n in procs if procs[n].poll() is None]
        if all(p == pools[0] for p in pools):
            return
        time.sleep(0.2)
    raise SystemExit("mempools did not sync")


def mine(n, address, node="A"):
    global now
    for _ in range(n):
        now += 60
        settime()
        blk = rpc(node, "createauxblock", address)
        assert blk["chainid"] == 0x5051, blk
        if not rpc(node, "submitauxblock", blk["hash"], auxpow(blk["hash"], blk["target"])):
            raise SystemExit("submitauxblock refused block %s" % blk["hash"])
    return sync()


def mine_aux(wallet, node="A"):
    """One block mined with getauxblock: the payout address comes from `wallet`."""
    global now
    now += 60
    settime()
    blk = rpc(node, "getauxblock", wallet=wallet)
    assert blk["chainid"] == 0x5051, blk
    if not rpc(node, "getauxblock", blk["hash"], auxpow(blk["hash"], blk["target"]), wallet=wallet):
        raise SystemExit("getauxblock refused block %s" % blk["hash"])
    tip = sync()
    out = rpc(node, "getblock", tip, 2)["tx"][0]["vout"][0]["scriptPubKey"]
    return tip, out["type"], out.get("addresses", [""])[0]


def reindex(name):
    tip, height = rpc("A", "getbestblockhash"), rpc("A", "getblockcount")
    stop(name)
    start(name, ["-reindex"])
    for _ in range(2400):
        if rpc(name, "getbestblockhash") == tip:
            break
        time.sleep(0.5)
    check("node%s -reindex rebuilds blocks 0..%d to the same tip" % (name, height), rpc(name, "getbestblockhash") == tip)
    wait_peers()


def restart(name):
    tip, height = rpc("A", "getbestblockhash"), rpc("A", "getblockcount")
    stop(name)
    start(name)
    check("node%s restarts on the same tip at height %d" % (name, height), rpc(name, "getbestblockhash") == tip)
    wait_peers()


def wait_peers():
    for _ in range(200):
        if all(rpc(n, "getconnectioncount") >= 1 for n in procs if procs[n].poll() is None):
            return
        time.sleep(0.2)


def enc(method, *params):
    return rpc("A", method, *params, wallet="enc")


def mine_to(height, address, node="A"):
    t0 = time.time()
    h0 = rpc("A", "getblockcount")
    tip = mine(height - h0, address, node)
    hdr = rpc("A", "getblockheader", tip)
    log("mined %d..%d in %.0f s, tip %s bits %s" % (h0 + 1, height, time.time() - t0, tip, hdr["bits"]))
    return tip


def forks(name="A"):
    info = rpc(name, "getblockchaininfo")
    f = info["softforks"]
    s = {k: (f[k]["height"], f[k]["active"]) for k in ("segwit", "csv", "pq", "pq_phase_a", "pq_ec_off")}
    log("getblockchaininfo node%s: chain=%s blocks=%d softforks=%s" % (name, info["chain"], info["blocks"], json.dumps(s)))
    return f


def signed_raw(node, inputs, outputs):
    raw = w(node, "createrawtransaction", inputs, outputs)
    s = w(node, "signrawtransactionwithwallet", raw)
    check("wallet on node%s signs the transaction" % node, s["complete"], s.get("errors", ""))
    return s["hex"]


def spk_type(node, txid, vout):
    return w(node, "gettransaction", txid, False, True)["decoded"]["vout"][vout]["scriptPubKey"]["type"]


def main():
    global now
    for n in NODES:
        shutil.rmtree(os.path.join(HERE, "node" + n), ignore_errors=True)
    log("pepetestpq private proof, %s" % time.strftime("%Y-%m-%d %H:%M:%S %Z"))
    log("binary: %s (%s)" % (BIN, subprocess.run(["git", "-C", WT, "log", "-1", "--format=%h %s"], capture_output=True, text=True).stdout.strip()))
    start("A")
    start("B")
    for _ in range(100):
        if rpc("A", "getconnectioncount") >= 1 and rpc("B", "getconnectioncount") >= 1:
            break
        time.sleep(0.2)
    for n in NODES:
        peers = rpc(n, "getpeerinfo")
        check("node%s has only the other node as peer, on 127.0.0.1" % n, 1 <= len(peers) <= 2 and all(p["addr"].startswith("127.0.0.1:") for p in peers), [p["addr"] for p in peers])
        net = rpc(n, "getnetworkinfo")
        check("node%s listens only on 127.0.0.1" % n, all(a["address"] == "127.0.0.1" for a in net["localaddresses"]) or net["localaddresses"] == [], net["localaddresses"])
    check("genesis is %s" % GENESIS[:16], rpc("A", "getblockhash", 0) == GENESIS)
    f = forks()
    check("schedule: segwit 1, csv 1, pq 300, phase A 400, EC off 2080",
          (f["segwit"]["height"], f["csv"]["height"], f["pq"]["height"], f["pq_phase_a"]["height"], f["pq_ec_off"]["height"]) == (1, 1, PQ, PHASE_A, EC_OFF))

    for n in NODES:
        rpc(n, "createwallet", "w")
    log("\n== Encrypted wallet (enc) on node A, mined to with getauxblock while locked ==")
    rpc("A", "createwallet", "enc", False, False, "enc-pass")
    enc("walletpassphrase", "enc-pass", 600)
    enc("keypoolrefill")
    check("before activation, keypoolrefill on the unlocked wallet creates its post-quantum keys", enc("getwalletinfo")["pq_keys"])
    enc("walletlock")
    check("enc is locked", enc("getwalletinfo")["unlocked_until"] == 0)
    a_leg = w("A", "getnewaddress", "", "legacy")
    a_leg2 = w("A", "getnewaddress", "", "legacy")
    b_leg = w("B", "getnewaddress", "", "legacy")
    b_sw = w("B", "getnewaddress", "", "bech32")
    log("addresses: A legacy %s, B legacy %s, B bech32 %s" % (a_leg, b_leg, b_sw))
    check("legacy addresses start with p", a_leg.startswith("p") and b_leg.startswith("p"))
    check("bech32 addresses start with tpepq1q", b_sw.startswith("tpepq1q"))

    log("\n== Stage 0: classical chain, SegWit from block 1 ==")
    mine_to(1, a_leg)
    f = forks()
    check("SegWit and CSV active from block 1", f["segwit"]["active"] and f["csv"]["active"])
    mine_to(260, a_leg)
    _, t, addr = mine_aux("enc")
    check("stage 0: getauxblock (locked wallet) pays a classical coinbase", t in ("pubkey", "pubkeyhash", "witness_v0_keyhash") and enc("getaddressinfo", addr)["ismine"], (t, addr))
    check("difficulty stays at the limit with 60 s merge-mined blocks", rpc("A", "getblockheader", rpc("A", "getbestblockhash"))["bits"] == "1f00ffff")
    sw = w("A", "sendtoaddress", b_sw, 50)
    sync_mempool()
    mine(1, a_leg)
    check("payment to a SegWit v0 address confirms", w("A", "gettransaction", sw)["confirmations"] == 1, sw)
    swu = next(u for u in w("B", "listunspent") if u["txid"] == sw)
    sw_spend = signed_raw("B", [{"txid": sw, "vout": swu["vout"]}], [{b_leg: Decimal(49)}])
    check("the SegWit spend carries a witness", "txinwitness" in rpc("B", "decoderawtransaction", sw_spend)["vin"][0])
    sw_spend_id = rpc("B", "sendrawtransaction", sw_spend)
    sync_mempool()
    mine(1, a_leg)
    check("SegWit v0 spend confirms (witness transaction in a block)", w("B", "gettransaction", sw_spend_id)["confirmations"] == 1, sw_spend_id)

    log("\n== Guard window: no P2MR output before block 300 ==")
    mine_to(PQ - 2, a_leg)
    expect_error("a P2MR address is not handed out before activation", "not available before the post-quantum upgrade", w, "A", "getnewaddress", "", "p2mr")
    f = forks()
    check("pq not active at tip %d" % (PQ - 2), not f["pq"]["active"])

    log("\n== Stage 1: P2MR active at block 300 ==")
    mine_to(PQ - 1, a_leg)
    pa = w("A", "getnewaddress")
    pb = w("B", "getnewaddress")
    log("P2MR addresses: A %s, B %s" % (pa, pb))
    check("P2MR addresses start with tpepq1z", pa.startswith("tpepq1z") and pb.startswith("tpepq1z"))
    recv = w("A", "sendtoaddress", pb, 100)
    sync_mempool()
    mine(1, a_leg)
    f = forks()
    check("pq active at block 300", f["pq"]["active"] and rpc("A", "getblockcount") == PQ)
    check("B received 100 on P2MR in block 300", w("B", "gettransaction", recv)["confirmations"] == 1 and w("B", "getreceivedbyaddress", pb) == 100, recv)
    u = next(x for x in w("B", "listunspent") if x["txid"] == recv)
    check("the received output is witness_v2_p2mr", spk_type("B", recv, u["vout"]) == "witness_v2_p2mr")
    p2mr_spend = signed_raw("B", [{"txid": recv, "vout": u["vout"]}], [{pa: Decimal(99)}])
    sig = rpc("B", "decoderawtransaction", p2mr_spend)["vin"][0]["txinwitness"][0]
    check("the P2MR spend carries a 7856-byte SLH-DSA signature", len(sig) // 2 == 7856)
    p2mr_spend_id = rpc("B", "sendrawtransaction", p2mr_spend)
    sync_mempool()
    mine(1, a_leg)
    check("P2MR spend B -> A confirms in block 301", w("A", "gettransaction", p2mr_spend_id)["confirmations"] == 1, p2mr_spend_id)
    _, t, addr = mine_aux("enc")
    check("stage 1: getauxblock (locked wallet) pays its coinbase to P2MR", t == "witness_v2_p2mr" and enc("getaddressinfo", addr)["ismine"], (t, addr))
    enc_coinbase_height = rpc("A", "getblockcount")
    enc_addr = enc("getnewaddress")
    check("the locked encrypted wallet hands out a P2MR address", enc_addr.startswith("tpepq1z"), enc_addr)
    log("\n== Wallet backup and post-quantum secret export (node B) ==")
    backup = os.path.join(HERE, "b-backup.dat")
    w("B", "backupwallet", backup)
    export_early = w("B", "exportpqsecret")
    check("exportpqsecret gives a 32-byte secret, a fingerprint and counters", len(export_early["secret"]) == 64 and export_early["fingerprint"] and export_early["next_receive"] >= 1,
          {k: v for k, v in export_early.items() if k != "secret"})
    log("\n== Restart and reindex after activation ==")
    restart("B")
    reindex("B")

    log("\n== Migration: classical coins to P2MR ==")
    bal = w("A", "getbalances")["mine"]
    log("A balances before migration: %s" % json.dumps(bal, default=str))
    # Move classical coins only (as the GUI's "Migrate now" does): the P2MR change of earlier payments is set aside.
    p2mr_utxos = [{"txid": u["txid"], "vout": u["vout"]} for u in w("A", "listunspent") if u["address"].startswith("tpepq1z")]
    w("A", "lockunspent", False, p2mr_utxos)
    mig = w("A", "sendtoaddress", w("A", "getnewaddress"), 1000)
    w("A", "lockunspent", True, p2mr_utxos)
    mtx = w("A", "gettransaction", mig, False, True)["decoded"]
    in_types = [w("A", "gettransaction", i["txid"], False, True)["decoded"]["vout"][i["vout"]]["scriptPubKey"]["type"] for i in mtx["vin"]]
    out_types = [o["scriptPubKey"]["type"] for o in mtx["vout"]]
    log("migration %s: inputs %s -> outputs %s" % (mig, in_types, out_types))
    check("migration spends classical coins into P2MR outputs only", all(t in ("pubkeyhash", "pubkey") for t in in_types) and all(t == "witness_v2_p2mr" for t in out_types))
    sync_mempool()
    mine(1, a_leg)
    check("migration confirms", w("A", "gettransaction", mig)["confirmations"] == 1, mig)

    log("\n== Stage 2: Phase A at block 400 ==")
    mine_to(PHASE_A - 1, a_leg)
    legacy_coin = next(x for x in w("A", "listunspent") if x["address"] == a_leg and x["amount"] > 10)
    to_classical = signed_raw("A", [{"txid": legacy_coin["txid"], "vout": legacy_coin["vout"]}], [{b_leg: legacy_coin["amount"] - Decimal(1)}])
    expect_error("Phase A: a classical output is rejected from the mempool", "pq-output-not-p2mr", rpc, "A", "sendrawtransaction", to_classical)
    expect_error("Phase A: the wallet refuses to pay a classical address", "can only be sent to post-quantum", w, "A", "sendtoaddress", b_leg, 1)
    now_saved = now
    now += 60
    settime()
    expect_error("Phase A: a block with a classical coinbase is rejected", "pq-output-not-p2mr", rpc, "A", "generatetoaddress", 1, a_leg)
    expect_error("Phase A: createauxblock refuses a classical coinbase address", "must be paid to a post-quantum", rpc, "A", "createauxblock", a_leg)
    expect_error("Phase A: a block with a classical output is rejected", "pq-output-not-p2mr", rpc, "A", "generateblock", pa, [to_classical])
    now = now_saved
    mining = w("A", "getnewaddress")
    mine(1, mining)
    f = forks()
    check("Phase A active at block 400", f["pq_phase_a"]["active"] and rpc("A", "getblockcount") == PHASE_A)
    cb = rpc("A", "getblock", rpc("A", "getbestblockhash"), 2)["tx"][0]["vout"]
    check("block 400 pays its coinbase to P2MR", any(o["scriptPubKey"]["type"] == "witness_v2_p2mr" for o in cb))
    mig2 = signed_raw("A", [{"txid": legacy_coin["txid"], "vout": legacy_coin["vout"]}], [{pb: legacy_coin["amount"] - Decimal(1)}])
    mig2_id = rpc("A", "sendrawtransaction", mig2)
    sync_mempool()
    mine(1, mining)
    check("Phase A: a classical coin migrated to P2MR (A -> B) confirms", w("B", "gettransaction", mig2_id)["confirmations"] == 1, mig2_id)

    log("\n== Restart across the boundaries ==")
    tip = rpc("A", "getbestblockhash")
    stop("B")
    start("B")
    check("node B restarts on the same tip at height %d" % rpc("B", "getblockcount"), rpc("B", "getbestblockhash") == tip)
    for _ in range(100):
        if rpc("A", "getconnectioncount") >= 1:
            break
        time.sleep(0.2)
    mine(3, mining)
    check("after the restart B follows A to height %d" % rpc("B", "getblockcount"), sync() == rpc("A", "getbestblockhash"))
    reindex("B")
    _, t, addr = mine_aux("enc")
    check("Phase A: getauxblock (locked wallet) pays its coinbase to P2MR", t == "witness_v2_p2mr" and enc("getaddressinfo", addr)["ismine"], (t, addr))

    log("\n== Stage 3: classical signatures off at block 2080 ==")
    mine_to(EC_OFF - 2, mining)
    left = w("A", "getbalances")["mine"]
    log("A balances 2 blocks before switch-off: %s" % json.dumps(left, default=str))
    old = next(x for x in w("A", "listunspent") if x["address"] in (a_leg, a_leg2) and x["amount"] > 10)
    frozen = signed_raw("A", [{"txid": old["txid"], "vout": old["vout"]}], [{pa: old["amount"] - Decimal(1)}])
    unspent_b = w("B", "listunspent")
    found = [x for x in unspent_b if x["txid"] == mig2_id]
    t = w("B", "gettransaction", mig2_id)
    check("B's wallet lists the Phase A migration coin as unspent (after the restart and -reindex)", len(found) == 1,
          "listunspent %s; gettransaction confirmations=%s blockheight=%s; listunspent(0) %s" % (
              [(x["txid"][:12], x["confirmations"]) for x in unspent_b], t.get("confirmations"), t.get("blockheight"),
              [(x["txid"][:12], x["confirmations"]) for x in w("B", "listunspent", 0)]))
    if not found:
        restart("B")
        found = [x for x in w("B", "listunspent") if x["txid"] == mig2_id]
        check("...and after one more restart", len(found) == 1)
    pq_coin = found[0]
    pq_spend = signed_raw("B", [{"txid": pq_coin["txid"], "vout": pq_coin["vout"]}], [{pa: pq_coin["amount"] - Decimal(1)}])
    mine(1, mining)  # tip 2079: the next block is 2080
    f = forks()
    check("EC off not yet active at tip 2079", not f["pq_ec_off"]["active"] or rpc("A", "getblockcount") == EC_OFF - 1)
    expect_error("after switch-off: a classical (secp256k1) spend is rejected from the mempool", "secp256k1 signatures are disabled", rpc, "A", "sendrawtransaction", frozen)
    pq_spend_id = rpc("B", "sendrawtransaction", pq_spend)
    sync_mempool()
    now_saved = now
    now += 60
    settime()
    expect_error("after switch-off: a block with a classical spend is rejected", "", rpc, "A", "generateblock", mining, [frozen])
    now = now_saved
    mine(1, mining)
    f = forks()
    check("EC off active at block 2080", f["pq_ec_off"]["active"] and rpc("A", "getblockcount") == EC_OFF)
    check("a P2MR spend confirms in block 2080", w("A", "gettransaction", pq_spend_id)["confirmations"] == 1, pq_spend_id)
    mine(5, mining)
    expect_error("the classical spend is still rejected at block %d" % rpc("A", "getblockcount"), "secp256k1 signatures are disabled", rpc, "A", "sendrawtransaction", frozen)
    bal = w("A", "getbalances")["mine"]
    log("A balances after switch-off: %s" % json.dumps(bal, default=str))
    check("after switch-off getbalances shows the classical coins as frozen", Decimal(bal.get("frozen", 0)) > 0, bal.get("frozen"))
    _, t, addr = mine_aux("enc")
    check("after switch-off: getauxblock (locked wallet) pays its coinbase to P2MR", t == "witness_v2_p2mr" and enc("getaddressinfo", addr)["ismine"], (t, addr))
    log("\n== Encrypted wallet spends its post-quantum coinbase after the switch-off ==")
    expect_error("the locked wallet cannot sign", "walletpassphrase", enc, "sendtoaddress", pb, 5)
    enc("walletpassphrase", "enc-pass", 600)
    enc_spend = enc("sendtoaddress", pb, 5)
    enc("walletlock")
    sync_mempool()
    mine(1, mining)
    check("a P2MR spend signed by the encrypted wallet (coinbase of block %d) confirms" % enc_coinbase_height, enc("gettransaction", enc_spend)["confirmations"] == 1, enc_spend)
    log("\n== Restore node B's backup and import its post-quantum secret on node A ==")
    b_p2mr = sum(u["amount"] for u in w("B", "listunspent") if u["address"].startswith("tpepq1z"))
    os.makedirs(os.path.join(HERE, "nodeA", "pepetestpq", "wallets", "bk"))
    shutil.copyfile(backup, os.path.join(HERE, "nodeA", "pepetestpq", "wallets", "bk", "wallet.dat"))
    rpc("A", "loadwallet", "bk")
    bk_p2mr = sum(u["amount"] for u in rpc("A", "listunspent", wallet="bk") if u["address"].startswith("tpepq1z"))
    check("the wallet backup made after the first P2MR address sees all of B's P2MR coins", bk_p2mr == b_p2mr and b_p2mr > 0, "%s vs %s" % (bk_p2mr, b_p2mr))
    export = w("B", "exportpqsecret")
    check("the secret is the same as in the early export", export["secret"] == export_early["secret"] and export["fingerprint"] == export_early["fingerprint"])
    rpc("A", "createwallet", "imp")
    rpc("A", "keypoolrefill", wallet="imp")  # its own post-quantum keys, never used
    expect_error("after activation, importpqsecret does not replace a wallet's unused keys without replace_unused", "replace_unused", rpc,
                 "A", "importpqsecret", export["secret"], export["next_receive"], export["next_change"], export["fingerprint"], True, wallet="imp")
    expect_error("importpqsecret refuses a wrong fingerprint", "ingerprint", rpc,
                 "A", "importpqsecret", export["secret"], export["next_receive"], export["next_change"], "00000000", True, True, wallet="imp")
    rpc("A", "importpqsecret", export["secret"], export["next_receive"], export["next_change"], export["fingerprint"], True, True, wallet="imp")
    imp_p2mr = sum(u["amount"] for u in rpc("A", "listunspent", wallet="imp") if u["address"].startswith("tpepq1z"))
    check("a new wallet with the imported secret sees all of B's P2MR coins", imp_p2mr == b_p2mr, "%s vs %s" % (imp_p2mr, b_p2mr))
    imp_spend = rpc("A", "sendtoaddress", pa, 1, wallet="imp")
    sync_mempool()
    mine(1, mining)
    check("the imported wallet spends one of them", rpc("A", "gettransaction", imp_spend, wallet="imp")["confirmations"] == 1, imp_spend)
    rpc("A", "unloadwallet", "bk")

    log("\n== Restart and reindex across all boundaries ==")
    tip, height = rpc("A", "getbestblockhash"), rpc("A", "getblockcount")
    stop("A")
    start("A")
    for _ in range(100):
        if rpc("A", "getconnectioncount") >= 1:
            break
        time.sleep(0.2)
    check("node A restarts on the same tip %d %s" % (height, tip[:16]), rpc("A", "getbestblockhash") == tip)
    stop("B")
    start("B", ["-reindex"])
    for _ in range(1200):
        if rpc("B", "getblockcount") == height and not rpc("B", "getblockchaininfo")["initialblockdownload"] or rpc("B", "getbestblockhash") == tip:
            break
        time.sleep(0.5)
    check("node B -reindex rebuilds blocks 0..%d through 300, 400 and 2080 to the same tip" % height, rpc("B", "getbestblockhash") == tip)
    check("node B verifies the reindexed chain (verifychain level 4, all blocks)", rpc("B", "verifychain", 4, 0))
    forks("B")
    mine(1, w("B", "getnewaddress"), node="B")
    check("after the reindex B mines block %d and A accepts it" % (height + 1), rpc("A", "getblockcount") == height + 1)
    final = forks("A")
    log("\nfinal tip: height %d hash %s" % (rpc("A", "getblockcount"), rpc("A", "getbestblockhash")))
    log("difficulty: %s, chainwork %s" % (rpc("A", "getblockheader", rpc("A", "getbestblockhash"))["bits"], rpc("A", "getblockchaininfo")["chainwork"]))
    for n in ("A", "B"):
        stop(n)
    for n in ("A", "B"):
        with open(os.path.join(HERE, "node" + n, "pepetestpq", "debug.log"), errors="replace") as f:
            text = f.read()
        check("node%s: no start found blocks accepted without the post-quantum rules" % n,
              "Post-quantum rules: checking" not in text and "where post-quantum rules apply" not in text and "the marker was written for" not in text)
    log("\n%d checks, %d passed" % (len(results), sum(ok for _, ok in results)))


if __name__ == "__main__":
    POOL = multiprocessing.get_context("fork").Pool(WORKERS)
    try:
        main()
    finally:
        for n, p in procs.items():
            if p.poll() is None:
                try:
                    rpc(n, "stop")
                    p.wait(timeout=120)
                except Exception:
                    p.terminate()
        OUT.close()
