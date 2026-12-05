# Post-quantum upgrade

This document is for node operators, miners, pools, exchanges and wallet
developers. It describes what the post-quantum upgrade changes, when, and what
each of them has to do.

**Status: no activation heights are set on mainnet or testnet.** Until they
are, nothing described here is in force and the node behaves as before.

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

`getblockchaininfo` reports the three stages under `softforks` (`pq`,
`pq_phase_a`, `pq_ec_off`) with their heights and whether each is active, once
heights are set.

The mempool is emptied at each stage boundary, because transactions accepted
under the previous rules may be invalid under the new ones. Wallets rebroadcast
what is still valid.

## Wallet users

- After activation, **move your coins to a post-quantum address of your own
  wallet before the classical switch-off.** In the graphical wallet the
  Overview page shows how much is still in classical addresses, how many
  blocks are left, and a "Migrate now" link that prepares the payment. On the
  command line, `getnewaddress` returns a post-quantum address after
  activation and `sendtoaddress` works as usual. Before activation the wallet
  hands out no post-quantum address at all (`getnewaddress "" p2mr` is
  refused), because coins sent to one could be spent by anyone until then.
- **HD wallets:** the post-quantum keys are derived from the wallet's HD
  master private key (HMAC-SHA512 with the tag `PEP-PQ-SECRET-v1`, then the
  per-address derivation). A backup of the wallet made before the
  post-quantum keys existed therefore recovers them: when such a backup is
  loaded after activation, an unencrypted wallet creates the keys and scans
  for their coins by itself; an encrypted one has to be unlocked, then
  `keypoolrefill` and `rescanblockchain` (`getwalletinfo` shows
  `pq_rescan_needed: true` until that rescan is done). The keys come from the HD master
  key in use when they were first created and do not change afterwards. A
  backup that holds a different HD seed (made before `sethdseed`, or, for a
  legacy wallet, before it was encrypted, which replaces the seed) does not
  derive them.
- **Wallets without an HD master key** (HD disabled, or only imported
  descriptors) use a random secret instead. For these, **make a new backup of
  the wallet file after the first post-quantum address is created**: older
  backups cannot recover post-quantum coins.
- `getwalletinfo` reports `pq_keys: true` once the wallet holds post-quantum
  keys; `exportpqsecret` reports `hd_derived`.
- A new backup after the first post-quantum addresses is still good practice
  for every wallet: it records how many addresses were handed out.
- `exportpqsecret` reveals the secret the post-quantum keys are derived from
  (32 bytes, hex), for a backup outside the wallet file, together with a
  short `fingerprint` and the counters `next_receive` and `next_change`.
  `importpqsecret "secret" next_receive next_change "fingerprint"` restores
  the keys in a wallet that has none, or whose post-quantum keys never handed
  out an address (such keys hold no coins and are replaced), and rescans. Write the three values
  down with the secret: the fingerprint catches a mistyped secret, and
  without the counters the restored wallet would hand out addresses that were
  already given to someone and might not see coins on later ones. Counters
  from an old export are a lower bound; if more addresses were handed out
  since, give larger numbers. Anyone who learns the secret can spend the
  wallet's post-quantum coins: keep it offline, like a seed phrase.
- **Encrypting a wallet** replaces its post-quantum keys together with the HD
  seed, as long as no post-quantum address was handed out yet (for example
  when the keys were only prepared with `keypoolrefill`). Once an address was
  handed out the keys may hold coins and are **not** replaced: any copy of
  the unencrypted file (or of an exported secret) can then still spend every
  post-quantum coin the wallet receives later. `encryptwallet` and the
  graphical wallet say so when it applies. If such a copy may exist somewhere
  you do not control, create a new wallet, encrypt it first, and move the
  coins to it. Encrypt a wallet before using it.
- **Restoring a backup:** a backup covers the addresses handed out before it
  was made plus the pool. If more than that many addresses were handed out
  after the backup, run `keypoolrefill` with a larger number and then
  `rescanblockchain`; coins on addresses beyond the pool are not seen until
  then. `getwalletinfo` reports `pq_rescan_needed: true` when a locked wallet
  saw payments near the end of its pool during a rescan and could not derive
  more keys: unlock it and rescan again.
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
  post-quantum addresses.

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
- **Pools that mine to a locked wallet with `getauxblock`:** before
  activation, unlock the wallet once and run `keypoolrefill`. This creates the
  post-quantum keys, so the wallet can pay to them while locked. Without it
  `getauxblock` fails at activation. Each block found uses one address; if the
  pool of keys runs out while the wallet is locked, `getauxblock` keeps paying
  the last address (and logs a warning) instead of stopping. Unlock and run
  `keypoolrefill` to get new addresses, and back up the wallet file after the
  keys are created.
- Blocks built by `getauxblock` / `createauxblock` include SegWit and
  post-quantum transactions.
- Merge mining (AuxPoW, chain ID 63, required from block 42,000) is
  unchanged. The parent chain's coinbase is not affected by these rules.
- Block weight limits are unchanged. Post-quantum witnesses are large, so a
  block holds fewer post-quantum spends than classical ones.
- Validation cost: one post-quantum input takes about 8,150 weight units, so
  a block holds at most about 490 of them. Verifying one signature takes
  about 0.45 ms on a 2023 desktop CPU (Apple M2, one thread; see
  `bench/slhdsa.cpp`), so a block full of post-quantum spends verifies in
  about 0.2 s on one thread, and verified signatures are cached between the
  mempool and the block. This is below the worst case of classical scripts
  under the existing signature-operation limit.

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
  reports the same in `error`.
- PSBT workflows are supported for post-quantum inputs when the wallet that
  signs holds the key and the PSBT carries the UTXO of every input.
- After the switch-off, the wallet RPCs do not report a transaction or PSBT
  as complete while it spends a classical input, even if it is fully signed.
- The script-verification library (`libbitcoinconsensus`,
  `bitcoinconsensus_verify_script`) does not validate post-quantum spends: its
  interface carries no previous outputs, which the signature hash needs.
  Services that verify scripts through it must use a full node for
  post-quantum inputs.
- `decodescript` and `decoderawtransaction` report the output type
  `witness_v2_p2mr`.

## Relay policy

A post-quantum spend is non-standard, and not relayed, if it has an annex, a
tree of depth 0, or (for script leaves) a stack item larger than 80 bytes.
Unknown leaf versions are not relayed.

## Testing on regtest

Heights can be set only on regtest:

```
pepecoind -regtest -pqheight=300 -pqphaseadelay=20 -pqecoffdelay=300
```

`-pqphaseadelay` and `-pqecoffdelay` are counted from `-pqheight` and default
to 40,320 and 129,600 blocks (four weeks and about three months of one-minute
blocks). The guard window applies on regtest too: a block at a height in
`[pqheight - 1440, pqheight)` cannot contain a post-quantum output.
The functional tests `feature_pq_wallet.py`, `feature_pq_edge.py` and
`feature_pq_psbt.py` exercise the full life cycle.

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
