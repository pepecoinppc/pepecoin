Pepecoin Core 1.3.0 Release Notes (draft)
==========================================

This is a draft for a version that has not been released. Nothing in it is
dated, and no activation heights are set.

Please report bugs using the issue tracker at GitHub:

  <https://github.com/pepecoinppc/pepecoin/issues>

How to Upgrade
==============

Shut down the old version and wait until it has completely stopped, then run
the new one. Back up your wallet file first.

This version moves Pepecoin Core from the Dogecoin Core 1.14 codebase to the
Dogecoin Core 1.21 codebase. The chain, the consensus rules in force today and
the coins are the same.

**To be confirmed before release:** whether a 1.2.x data directory is upgraded
in place or needs `-reindex` (or a fresh sync), and the downgrade path. This
has not been validated against a mainnet data directory yet. Wallets that
create post-quantum keys, and descriptor wallets, cannot be opened by 1.2.x.

Notable changes
===============

New codebase
------------

- Descriptor wallets, multiple wallets loaded at once, PSBT, and the wallet
  tool, as in Dogecoin Core 1.21.
- Newer P2P, validation and RPC code, with the upstream fixes made since the
  1.14 codebase.
- The smallest unit is named ribbit (1 PEPE = 100,000,000 ribbit).

Post-quantum upgrade (not activated)
------------------------------------

The code for a staged move to post-quantum signatures is included and is
disabled on mainnet and testnet: no activation heights are set. See
[doc/post-quantum.md](post-quantum.md) for the rules and for what miners,
pools, exchanges and wallet users will have to do once heights are announced.

- New output type: Pay-to-Merkle-Root (BIP 360, witness version 2) with an
  SLH-DSA-SHA2-128s (FIPS 205) signature leaf.
- Three height-activated stages: post-quantum addresses valid; new outputs
  must be post-quantum; classical signatures switched off, which freezes
  coins still in classical addresses.
- Wallet: post-quantum addresses and signing for legacy and descriptor
  wallets, PSBT signing of post-quantum inputs, and balances for classical and
  frozen coins. Post-quantum keys are derived from the wallet's HD
  master key, so earlier backups of an HD wallet recover them. **Wallets
  without an HD master key use a random secret: back up the wallet file again
  after the first post-quantum address is created.**
- GUI: a notice on the Overview page with the amount still in classical
  addresses and the blocks left, a "Migrate now" action, and a "Frozen" line
  after the switch-off.

RPC changes
-----------

- `getblockchaininfo`: `softforks` reports `pq`, `pq_phase_a` and `pq_ec_off`
  once heights are set.
- `getbalances`: `classical`, `classical_immature`, `frozen`,
  `classical_switchoff_height` and `classical_blocks_left` under `mine`, once
  the upgrade is active.
- `getwalletinfo`: `pq_keys`.
- `getnewaddress`: address type `p2mr` (refused before activation).
- `getblocktemplate`: `coinbase_p2mr_required` and `pq_phase_a_height`, once
  heights are set.
- New `exportpqsecret` and `importpqsecret`: back up and restore the
  post-quantum keys without the wallet file.
- `keypoolrefill` also creates and extends the post-quantum key pool; new
  option `-pqkeypool` (default 100).
- `signrawtransactionwithwallet` reports `complete: false` for classical
  inputs after the switch-off.
- `importpqsecret` takes the address counters and the fingerprint that
  `exportpqsecret` reports; `getwalletinfo` reports `pq_rescan_needed`.
- No post-quantum output may be created in the 1,440 blocks before activation
  (`pq-output-premature`). Nodes must be upgraded before that window starts;
  a node upgraded later asks for a reindex.
- `getauxblock` and `createauxblock` pay to a post-quantum address when the
  stage of the block being built requires it; `createauxblock` refuses a
  payout address of the wrong kind for that stage.
- Scripts of the new type are reported as `witness_v2_p2mr`.

Known limitations
=================

- SegWit is not active on mainnet. The post-quantum upgrade cannot activate
  before it.
- Coins frozen by the classical switch-off cannot be recovered under the
  rules in this version.
