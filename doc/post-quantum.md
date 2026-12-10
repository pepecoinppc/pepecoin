# Post-quantum upgrade

This document is for node operators, miners, pools, exchanges and wallet
developers. It describes what the post-quantum upgrade changes, when, and what
each of them has to do.

**Status: no activation heights are set on mainnet or testnet.** Until they
are, nothing described here is in force and the node behaves as before.

**Testing and status.** How to build and test the upgrade, with a regtest
walkthrough: [post-quantum-testing.md](post-quantum-testing.md). What has been
verified and what is still missing: [post-quantum-status.md](post-quantum-status.md).
Instructions for automated agents: [../AGENTS.md](../AGENTS.md).

## Summary

Pepecoin's classical addresses are protected by secp256k1 (ECDSA) signatures,
which a large enough quantum computer could forge. The upgrade adds an output
type protected by a hash-based signature and then, in announced stages, retires
the classical ones.

| | |
|---|---|
| Output type | Pay-to-Merkle-Root (BIP 360), witness version 2, 32-byte program |
| Address | bech32m, starts with `pep1z` (mainnet), `tpep1z` (testnet), `rpep1z` (regtest) |
| Signature | SLH-DSA-SHA2-128s (FIPS 205), 7,856 bytes, in the witness |
| Leaf version | `0xc4` |
| Sighash | `SIGHASH_DEFAULT` only |
| Requires | SegWit active (not active on Pepecoin mainnet or testnet today) |

This series adds no MimbleWimble extension block (MWEB); MWEB is separate
work and is not covered here.

## The three stages

All three are block heights. Each rule applies to the block at that height and
to every block after it.

1. **Activation (`pq`).** Post-quantum addresses become valid. Wallets hand
   out post-quantum addresses for new payments. Classical addresses keep
   working. Paying a post-quantum address before this height is refused by the
   wallet, because until then anyone could spend such an output.
2. **Phase A (`pq_phase_a`).** Every new output must be post-quantum (or
   unspendable, such as `OP_RETURN`). This includes the block reward. Classical
   coins can still be spent, but only to post-quantum addresses.
3. **Classical switch-off (`pq_ec_off`).** Every secp256k1 signature check
   fails. Coins still held in classical addresses can no longer be spent: they
   are **frozen**. They are not destroyed and not moved, and their keys remain
   in the owner's wallet. There is no recovery mechanism today and none is
   promised.

The switch-off is always at least the coinbase maturity (240 blocks, Pepecoin's
maturity since block 1,000) plus 1,440 blocks (one day of one-minute blocks)
after Phase A, and the node refuses to start with a schedule that does
not respect this. The last classical block reward is the one just before
Phase A, so every mined coin matures and can be migrated before the
switch-off.

**Guard window.** In the 1,440 blocks before activation no post-quantum
output may be created at all (`pq-output-premature`). Below the activation
height such an output could be spent by anyone, and wallets start paying to
post-quantum addresses as soon as the next block is the activation block.
Without the guard, a miner able to replace the last blocks before activation
could confirm one of those payments early and take it in the same block; with
it, the miner would have to replace more than 1,440 blocks. This is a consensus
rule and part of the same soft fork.

**Upgrade before the guard window starts** (activation height minus 1,440). A
node upgraded inside the window, before activation, checks the blocks of the
window itself when it starts. A node upgraded at or after the activation
height did not check the blocks it accepted in the meantime against these
rules: it refuses to start and asks for the block database to be rebuilt
(`-reindex`).

The node keeps a marker in its block database that records the schedule it
enforced (the three heights and the guard window) and the last chain tips it
validated under the rules; it is written before every flush of the coins
database. At start, blocks of the active chain above the last validated tip
were accepted by software without the rules: an upgrade after the guard window
started, or a temporary **downgrade** to an older version. The same rule
applies to them: below activation they are checked, from activation on the
node refuses to start until `-reindex`. A marker written for another schedule
counts as missing. (On regtest a chain past activation only gets a warning,
unless `-pqstrictupgrade` is given, so that tests can change the schedule.)

`getblockchaininfo` reports the three stages under `softforks` (`pq`,
`pq_phase_a`, `pq_ec_off`) with their heights and whether each is active, once
heights are set.

The mempool is emptied at each stage boundary, because transactions accepted
under the previous rules may be invalid under the new ones. The wallet submits
and relays its pending transactions again as soon as the boundary block is
connected (or disconnected): those still valid go back into the mempool, the
others are abandoned at Phase A and at the switch-off. It does not do this
while the node is still syncing or with `-walletbroadcast=0`; the periodic
rebroadcast, or a restart, resubmits them later.

## Wallet users

- After activation, **move your coins to a post-quantum address of your own
  wallet before the classical switch-off.** In the graphical wallet the
  Overview page shows how much is still in classical addresses, how many
  blocks are left, and a "Migrate now" link that prepares the payment. On the
  command line, `getnewaddress` returns a post-quantum address after
  activation and `sendtoaddress` works as usual. Before activation the wallet
  hands out no post-quantum address at all (`getnewaddress "" p2mr` is
  refused), because coins sent to one could be spent by anyone until then.
- **Back up after the first post-quantum key.** The post-quantum keys come
  from a random 32-byte secret, stored with the wallet's other private keys
  (encrypted if the wallet is). It is never derived from the HD seed or
  master key: their public key is in clear in the wallet file and in
  descriptor and xpub exports, and a quantum attacker who has it can compute
  the private key, and with it anything derived from it. So **an older backup
  or the HD seed alone does not recover post-quantum coins.** As soon as the
  wallet has its post-quantum keys (`getwalletinfo` reports `pq_keys: true`;
  the graphical wallet asks for a new backup at that moment), make a new
  backup of the wallet file, or keep the output of `exportpqsecret` in a safe
  place. A later backup also records how many addresses were handed out.
- `exportpqsecret` reveals the secret the post-quantum keys are derived from
  (32 bytes, hex), for a backup outside the wallet file, together with a
  short `fingerprint` and the counters `next_receive` and `next_change`.
  `importpqsecret "secret" next_receive next_change "fingerprint"` restores
  the keys in a wallet that has none, and rescans. Before activation it also
  replaces post-quantum keys that never handed out an address (they hold no
  coins). From activation on, and while the node is still syncing, it does
  not: another copy of the same wallet may have handed out addresses that this
  file does not record. Import into a new wallet instead, or, only if no copy
  ever handed out a post-quantum address, pass `replace_unused=true` (the sixth
  argument). Write the three values
  down with the secret: the fingerprint catches a mistyped secret, and
  without the counters the restored wallet would hand out addresses that were
  already given to someone and might not see coins on later ones. Counters
  from an old export are a lower bound; if more addresses were handed out
  since, give larger numbers. The counters go up to 100,000 addresses per
  account (receive and change); a wallet that reaches that number stops
  handing out post-quantum addresses, so that every exported counter can be
  imported again. Anyone who learns the secret can spend the wallet's
  post-quantum coins: keep it offline, like a seed phrase.
- **Encrypting a wallet** replaces its post-quantum keys together with the HD
  seed, as long as no post-quantum address was handed out yet (for example
  when the keys were only prepared with `keypoolrefill`), the upgrade is not
  active yet and the node has finished syncing (while it syncs it cannot tell
  whether the upgrade is active); back up again after encrypting. Once an address was handed out,
  or from activation on, the keys may hold coins and are **not** replaced: any copy of
  the unencrypted file (or of an exported secret) can then still spend every
  post-quantum coin the wallet receives later. `encryptwallet` and the
  graphical wallet say so when it applies. If such a copy may exist somewhere
  you do not control, create a new wallet, encrypt it first, and move the
  coins to it. Encrypt a wallet before using it. When the keys are replaced,
  `encryptwallet` says so too: an earlier output of `exportpqsecret` no longer
  covers the wallet, so run it again.
- **Restoring a backup:** a backup covers the addresses handed out before it
  was made plus the pool. If more than that many addresses were handed out
  after the backup, run `keypoolrefill` with a larger number and then
  `rescanblockchain`; coins on addresses beyond the pool are not seen until
  then. An unlocked rescan that finds addresses in use extends the pool as
  it goes, but the keys it derives on the way were not looked for in the
  blocks before them (addresses are not always paid in the order they were
  handed out). A rescan during which the wallet derives any post-quantum
  key (for an address found in use, or one handed out while it runs)
  records that a rescan is still needed (see below), also when the wallet
  was unlocked only during the scan: run `rescanblockchain` again until
  `getwalletinfo` no longer reports it. Only a rescan that, under the
  conditions below, derives no key while it runs clears it (an address
  found among keys it already held, for example after `keypoolrefill`, was
  looked for in every block). A rescan that cannot extend the pool before
  it starts does not clear it. Each post-quantum key takes tens of milliseconds to derive, for
  receive and change addresses alike, and the wallet (and the node's block
  processing, which waits for it) is busy meanwhile: `keypoolrefill 1000`
  takes about a minute; ask for what you need rather than the maximum
  (10000).
- **A locked wallet can fall behind its own addresses.** It cannot derive new
  post-quantum keys, so when a block pays its last stored key, coins on the
  addresses after it are not seen. Because it cannot extend its pool, it
  records a need for a rescan whenever a block pays a post-quantum address
  it had not handed out, even one well inside a pool filled with
  `keypoolrefill` (a cautious warning). The wallet records this in its file:
  `getwalletinfo` reports `pq_rescan_needed: true`, `pq_rescan_from` (the
  activation height) and `pq_rescan_noticed_at` (the lowest block where it was
  noticed), and the wallet warns every time it is loaded. Unlock it and run
  `rescanblockchain` from the activation height or lower, without a stop
  height; only such a rescan, started and finished while unlocked, that
  derives no key while it runs clears the record.
  `pq_rescan_noticed_at` can also be the start of a rescan during which
  keys were derived (see above).
  Unlocking also tops the keys up.
- After a restart, a locked encrypted wallet hands out post-quantum addresses
  only if its stored public keys match a checksum written the last time it
  was unlocked. If they do not (a damaged or altered file), it asks to be
  unlocked once, so that the keys are derived again from the secret.
- A wallet transaction that a stage makes invalid (a payment to a classical
  address still unconfirmed at Phase A, or a classical spend still unconfirmed
  at the switch-off) is marked abandoned automatically, so its inputs can be
  spent again where the rules still allow it.
- Coins locked by a classical script with a time lock that expires after the
  switch-off (for example a pre-signed `OP_CHECKLOCKTIMEVERIFY` contract)
  cannot be migrated by a signature made later. Close such contracts and move
  the coins before the switch-off.
- `getbalances` reports, under `mine`, once the upgrade is active:
  `classical` (still to migrate), `classical_immature` (the part that is newly
  mined and cannot be moved yet), `frozen` (after the switch-off),
  `classical_switchoff_height` and `classical_blocks_left`.
- Post-quantum signatures are large. A transaction pays for about 2,000
  virtual bytes per post-quantum input, so consolidate when fees are low and
  avoid creating many small outputs.
- Watch-only wallets and wallets without private keys cannot create
  post-quantum addresses, also not for change. A payment prepared in such a
  wallet (for example a PSBT for an offline signer) needs a change address
  from the wallet that holds the keys (`changeAddress` in
  `walletcreatefundedpsbt`).
- A blank wallet (`createwallet` with `blank=true`) that imported a secret
  with `importpqsecret` hands out post-quantum receive and change addresses
  once the upgrade is active.
- A post-quantum change address is used up only by a transaction that pays
  change: a transaction without change gives it back, and the alternative the
  wallet builds to compare fees reuses the change address of the first one (if
  the alternative is sent and has no change, that address stays used up).
  One address can still be skipped: when the first transaction has no change
  but the alternative takes the address it gave back and pays change to it,
  and when a built transaction is then refused by the post-quantum output
  rules. Classical change keys are handled as before. `fundrawtransaction`,
  `walletcreatefundedpsbt` and a payment prepared in the graphical wallet keep
  their change address even if they are never sent, as a classical wallet
  does. The wallet looks 100 addresses ahead (`-pqkeypool`): after many
  prepared but unsent payments, a restored backup may need `keypoolrefill`
  with a larger number and a rescan to see later change.
- The checksum a locked wallet checks covers its stored post-quantum public
  keys, not the address counters. A file whose counters were set back (by
  damage or by someone with access to it) hands out addresses again that were
  already given: a privacy loss, not a loss of coins.
- `signrawtransactionwithkey` cannot sign a post-quantum input (the key is in
  the wallet that holds the secret); it keeps the witness that wallet put
  there and reports an unsigned post-quantum input as an error.
  `combinerawtransaction` keeps the post-quantum witness too. Both judge
  completeness by the rules of the next block: after the switch-off a
  classical input is never complete, however well it is signed.

## Miners and pools

- **Before Phase A, switch the payout to a post-quantum address.** From Phase A
  a block whose coinbase pays a classical script is invalid
  (`pq-output-not-p2mr`).
- `getblocktemplate` needs no change on the node side; the pool builds the
  coinbase and must pay to a post-quantum script from Phase A.
- `getblocktemplate` reports `coinbase_p2mr_allowed`,
  `coinbase_p2mr_required` and `pq_phase_a_height` once heights are set. A
  pool that builds its own coinbase must not pay to a post-quantum script
  while `coinbase_p2mr_allowed` is false.
- `getauxblock` / `createauxblock` follow the stage of the block being built:
  the wallet payout is classical before activation and post-quantum from
  activation on. `createauxblock` refuses a post-quantum payout address before
  activation and a classical one from Phase A.
- **Pools and services that sign payouts with their own code:** follow
  [p2mr-signing.md](p2mr-signing.md) and check against its test vectors.
  A P2MR output with only the post-quantum leaf (no padding leaf) is
  anyone-can-spend.
- **Pools that mine to a locked wallet with `getauxblock`:** before
  activation, unlock the wallet once and run `keypoolrefill`. This creates the
  post-quantum keys, so the wallet can pay to them while locked. Without it
  `getauxblock` keeps paying classical keys from activation (and logs a
  warning) and fails from Phase A, when classical payouts are no longer valid. Each block found uses one address; if the
  pool of keys runs out while the wallet is locked, `getauxblock` keeps paying
  the last address (and logs a warning) instead of stopping, until the node
  restarts or the wallet is loaded again: then it stops with an error until the
  wallet is unlocked. Unlock and run
  `keypoolrefill` to get new addresses, and back up the wallet file after the
  keys are created. The payout address is kept until a block that pays it is
  accepted, and only for the wallet that handed it out: a wallet file
  replaced by a backup under the same name gets a new address recorded in its
  own file, so it does not hand that address out again.
- Blocks built by `getauxblock` / `createauxblock` include SegWit and
  post-quantum transactions.
- **Template age.** `getauxblock` / `createauxblock` return the same template
  (same `hash`) for 60 seconds, then build a new one with the current time
  and mempool, also when the mempool did not change. v1.1.0 built a new one
  only when the mempool had changed, so with a quiet mempool a block carried
  the time of the first request after the previous block, however long it
  took to find, and that skews the difficulty adjustment. Ask for work again
  at least once a minute. A replaced template can still be submitted while
  the tip is the same (the node keeps the last 100 for one tip).
- **With merge mining, the pool's share rate sets the pace of this chain.**
  A solution is checked against this chain's target only when it reaches the
  pool: each share gives at most one block here. When this chain's difficulty
  is low compared with the pool's share difficulty (a new or test network, or
  after hashrate left), blocks come at the share rate, not at this chain's
  target spacing. In the December 2026 test run, share difficulty 4096 at
  about 700 kH/s gave a block every 8 to 19 minutes; share difficulty 512
  gave about one a minute.
- **Fees of large migration transactions.** The node relays a transaction
  that pays 0.001 PEP per kvB (`-minrelaytxfee`), but its block templates
  (`getblocktemplate`, `getauxblock`, `createauxblock`) only take
  transactions that pay 0.01 PEP per kvB (`-blockmintxfee`). A transaction
  between the two waits in the mempool until a miner with a lower
  `-blockmintxfee` takes it. This is as in v1.1.0, but migration sweeps are
  large (about 148 vB per classical input, about 2,040 vB per post-quantum
  input): compute the fee from the size.
- **Signing time.** An SLH-DSA-SHA2-128s signature takes about 0.4 to 0.5 s
  on one thread with the node's code (Apple M2 Ultra). An independent Go
  implementation used by a pool in the December 2026 test run took 144 to
  401 ms on one core and 25 to 108 ms on all cores, per input, depending on
  the CPU. A payout with many post-quantum inputs takes that long for each
  of them: sign inputs in parallel, and plan payout batches for it.
  Verifying takes 0.15 to 0.44 ms per input.
- Merge mining (AuxPoW, chain ID 63, required from block 42,000) is
  unchanged. The parent chain's coinbase is not affected by these rules.
- Block weight limits are unchanged. Post-quantum witnesses are large, so a
  block holds fewer post-quantum spends than classical ones.
- Validation cost: one post-quantum input takes about 8,150 weight units, so
  a block holds at most about 490 of them. Verifying one input (signature
  hash and SLH-DSA check) takes about 0.44 ms on a 2023 desktop CPU (Apple M2
  Ultra, one thread; `bench_dogecoin -filter='P2MR.*'`), and 490 of them take
  about 0.41 s on one thread (`P2MRVerifyBlock490`). Script checks run on
  `-par` threads, and verified signatures are cached between the mempool and
  the block.

## Exchanges and services

- Upgrade nodes before activation. A node that does not know the rules will
  follow an invalid chain once a rule it does not enforce is broken.
- Support bech32m addresses with witness version 2 for withdrawals after
  activation; from Phase A withdrawals can only go to such addresses.
- Generate new deposit addresses after activation (they will be
  post-quantum), and migrate hot and cold wallet balances before the
  switch-off. Cold storage needs the most lead time.
- Back up wallet files again after post-quantum keys are created.
- `getbalances` reports `classical` and `frozen` for watch-only coins too
  (under `watchonly`); after the switch-off they are not counted as trusted.
- `finalizepsbt` does not report a transaction complete after the switch-off
  if it spends a classical output, and says why in `warning`; `analyzepsbt`
  reports the same in `error`. This includes PSBTs signed before the
  switch-off. The PSBT RPCs, the wallet's signer and the automatic abandoning
  of wallet transactions use one rule to decide which inputs can no longer be
  spent: anything but a post-quantum leaf, including classical inputs whose
  previous output the PSBT does not carry (the wallet then looks it up).
- PSBT workflows are supported for post-quantum inputs when the wallet that
  signs holds the key and the PSBT carries the UTXO of every input.
- After the switch-off, the wallet RPCs do not report a transaction or PSBT
  as complete while it spends a classical input, even if it is fully signed.
- The script-verification library (`libbitcoinconsensus`,
  `bitcoinconsensus_verify_script`) does not validate post-quantum spends: its
  interface carries no previous outputs, which the signature hash needs.
  Services that verify scripts through it must use a full node for
  post-quantum inputs.
- `decodescript`, `decoderawtransaction`, `getrawtransaction` (verbose) and
  `getblock` (verbosity 2) report the output type `witness_v2_p2mr`, and the
  address in the `addresses` array with `reqSigs` 1, as for every other output
  type. There is no single `address` field (that is the format of later
  Bitcoin Core versions): explorers and pools read `addresses[0]`.

## Relay policy

A post-quantum spend is non-standard, and not relayed, if it has an annex, a
tree of depth 0, or (for script leaves) a stack item larger than 80 bytes.
Unknown leaf versions are not relayed.

Before activation a transaction that pays to a witness version 2 output is not
relayed or mined (`p2mr-not-active`): such an output could be spent by anyone
once it is in a block. This also applies on mainnet and testnet, where no
heights are set, and is the one relay-policy difference from the previous
version there. The dust threshold of a P2MR output counts the size of its
spend (a 7,856-byte signature).

## Testing on regtest

Heights can be set only on regtest:

```
pepecoind -regtest -pqheight=300 -pqphaseadelay=20 -pqecoffdelay=300
```

`-pqphaseadelay` and `-pqecoffdelay` are counted from `-pqheight` and default
to 40,320 and 129,600 blocks (four weeks and about three months of one-minute
blocks). The guard window applies on regtest too: a block at a height in
`[pqheight - 1440, pqheight)` cannot contain a post-quantum output. A block
rejected under one schedule stays marked invalid when the schedule of an
existing regtest chain is changed: clear it with `reconsiderblock`, or start a
new chain. The values must be whole numbers (anything else is refused).
The functional tests `feature_pq_wallet.py`, `feature_pq_edge.py` and
`feature_pq_psbt.py` exercise the full life cycle; `feature_pq_rescan.py`,
`feature_pq_getauxblock.py`, `feature_pq_upgrade.py` and
`feature_pq_rules_marker.py` cover the rescan record, the mining payout and
the block database marker; `feature_pq_rawsign.py`, `feature_pq_change.py` and
`feature_pq_resend.py` cover raw-transaction signing, change addresses and
pending payments at a stage boundary. The unit tests include the NIST ACVP known-answer
vectors for SLH-DSA-SHA2-128s (`slhdsa_acvp_tests`), and
`feature_pq_pepetestpq.py` covers the public test network's parameters.

## Public test network

`-chain=pepetestpq` is a public test network with the whole post-quantum
schedule fixed in its chain parameters, so anyone can join it and see every
stage. It has no MWEB code and cannot connect to the MWEB `pepetest`
network or be confused with it:

| | pepetestpq |
|---|---|
| Message start (magic) | `fa c2 9e 51` |
| P2P / RPC / onion ports | 44984 / 44985 / 44986 |
| Data directory | `pepetestpq/` |
| Genesis | `c1d5bb32bda438a3b8c51616f117ba7cbc0384a8a73e0f45574638b95326e85b` (2026-12-01 00:00 UTC) |
| Addresses | legacy `p…` (version 117), P2SH `Q…` (58), Bech32 `tpepq1…`, P2MR `tpepq1z…` |
| Coinbase maturity | 240 blocks |
| Merged mining | AuxPoW chain ID 0x5051 (20561) from block 1, not mainnet's 63, so a pool can merge-mine both in one tree; plain blocks are also accepted |
| Difficulty | DigiShield, one-minute blocks, limit `0x1f00ffff` |

The heights are the lowest the schedule checks allow:

| Height | Stage |
|---|---|
| 1 | SegWit, CSV, CHECKLOCKTIMEVERIFY (BIP65) and strict DER (BIP66) active |
| 300 | P2MR outputs valid (`pq`) |
| 400 | Phase A: new outputs must be P2MR (`pq_phase_a`) |
| 2080 | Classical signatures off (`pq_ec_off`) |

Every block below 300 is in the 1,440-block guard window, so no P2MR output
can exist before activation. Coinbases from block 1 mature at block 241, so
classical coins exist to migrate before Phase A. The switch-off is 240 + 1,440
blocks after Phase A, the minimum `IsPQScheduleSane` accepts, so the last
classical coinbase (block 399) is spendable for at least 1,440 blocks before classical
signatures stop. `-pqheight`, `-pqphaseadelay`, `-pqecoffdelay` and
`-segwitheight` (and `-vbparams`) are not read on this network. The graphical
wallet keeps its settings apart from the other networks (`Pepecoin-Qt-pepetestpq`). The network has no permanent seed
nodes; connect with `-addnode` or `-connect`. Its relay policy is
mainnet's (`-acceptnonstdtxn` is off by default). While the tip is more than
24 hours old (at the start, or after a pause) nodes are in initial block
download and `getauxblock` refuses to work: mine one block with
`generatetoaddress`, or start the miners with `-maxtipage`.

## RPC summary

| RPC | Post-quantum fields and arguments |
|---|---|
| `getblockchaininfo` | `softforks`: `pq`, `pq_phase_a`, `pq_ec_off` |
| `getblocktemplate` | `coinbase_p2mr_allowed`, `coinbase_p2mr_required`, `pq_phase_a_height` |
| `getwalletinfo` | `pq_keys`, `pq_rescan_needed`, `pq_rescan_from`, `pq_rescan_noticed_at` |
| `getbalances` | `classical`, `classical_immature`, `frozen`, `classical_switchoff_height`, `classical_blocks_left` |
| `getnewaddress` | address type `p2mr` (the default from activation on) |
| `exportpqsecret` | `secret`, `fingerprint`, `next_receive`, `next_change` |
| `importpqsecret` | `secret`, `next_receive`, `next_change`, `fingerprint`, `rescan`, `replace_unused` |
| `finalizepsbt` / `analyzepsbt` | `warning` / `error` for inputs that cannot be spent after the switch-off |
| `encryptwallet` | says when the post-quantum keys were not replaced |
| `decodescript`, `decoderawtransaction`, `getrawtransaction`, `getblock` | output type `witness_v2_p2mr`; the address in `addresses` |

## Notes for wallet and protocol developers

- A P2MR output commits to a Merkle tree of leaves. Never create a tree of
  depth 0 (a single leaf whose control block has no sibling): as in BIP 360
  such an output can be spent by anyone until the switch-off, and is frozen
  from it on. The wallet always pairs the post-quantum leaf with a padding
  leaf, so its trees have depth 1.
- Leaf versions other than the post-quantum one (0xc4) are left open until
  the switch-off, so that a soft fork can give one a meaning (for example
  another signature scheme). From the switch-off every other leaf version
  fails. A new scheme must therefore be defined, as a soft fork, before the
  switch-off; adding one later is a hard fork. Whether to reserve such a leaf
  version now is an open decision.
- The switch-off rule (`SCRIPT_VERIFY_NO_EC`) assumes the witness rules are
  enforced: the node only schedules it on a network where segwit is active
  first (PQHeight is never below the segwit height). Software that builds its
  own script flag sets must not use it without `SCRIPT_VERIFY_WITNESS`.
- A P2MR script leaf (leaf version 0xc0, Tapscript rules) runs under the
  block's script flags, so `OP_CHECKLOCKTIMEVERIFY` and
  `OP_CHECKSEQUENCEVERIFY` would do nothing in it while BIP65 or CSV is not
  active. A schedule is accepted only if both are active by PQHeight
  (regtest only warns: its BIP65 height is 1351).
- `-assumevalid` skips the script checks, P2MR ones included, of the given
  block and its ancestors, as for any other script; the other post-quantum
  rules are always checked. The block database marker records that the rules
  were enforced in that sense.

## Before mainnet activation

These are the conditions the project set for itself; none of them is met by
the code alone.

- SegWit activation height chosen and announced (the upgrade cannot activate
  before it).
- A public testnet run through all three stages.
- An independent review of the consensus and cryptography code.
- The activation height must be later than the release date plus the guard
  window (1,440 blocks, one day) plus a margin for operators to upgrade.
  Software that does not know the rules still relays and mines post-quantum
  outputs, so a guard window that starts before upgraded nodes are deployed
  could be violated by anyone and split the chain at launch.
- Activation heights announced with enough notice for exchanges, pools and
  holders of cold storage. The minimum the node accepts between Phase A and
  the switch-off is not a recommendation: the intended window is about three
  months from activation to the switch-off, with Phase A no sooner than four
  weeks after activation so that pools can change their payout address.
  Shortening a window later is a soft fork; lengthening it after release is a
  hard fork.
