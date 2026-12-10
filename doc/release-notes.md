Pepecoin Core 1.2.0 Release Notes (draft)
==========================================

This is a draft for a version that has not been released.

Please report bugs using the issue tracker at GitHub:

  <https://github.com/pepecoinppc/pepecoin/issues>

Post-quantum upgrade (not scheduled)
------------------------------------

This version contains the code for a staged post-quantum upgrade. **No
activation heights are set on mainnet or testnet**, so none of it is in force
there and the node behaves as before. It can be tried on regtest
(`-pqheight`, `-pqphaseadelay`, `-pqecoffdelay`). The full description, with
what node operators, miners, pools, exchanges and wallet developers have to
do, is in [post-quantum.md](post-quantum.md).

- **New output type.** Pay-to-Merkle-Root (BIP 360, witness version 2) with an
  SLH-DSA-SHA2-128s (FIPS 205) signature of 7,856 bytes. Addresses start with
  `pep1z` (mainnet), `tpep1z` (testnet) and `rpep1z` (regtest). It requires
  SegWit, which is not active on mainnet or testnet today.
- **Three stages, by block height.** Activation: post-quantum addresses become
  valid and wallets hand them out. Phase A: every new output, the block reward
  included, must be post-quantum; classical coins can still be spent to
  post-quantum addresses. Switch-off: secp256k1 signatures stop being valid and
  coins left in classical addresses are frozen. The switch-off is at least
  240 + 1,440 blocks after Phase A, and no post-quantum output may be created
  in the 1,440 blocks before activation.
- **Mempool.** The mempool is emptied at each stage boundary; wallets submit
  their pending transactions again at once.
- **Wallet.** Post-quantum keys come from a random secret kept in the wallet
  (encrypted with it). Back it up with `exportpqsecret` and restore it with
  `importpqsecret`, or make a new wallet backup once `getwalletinfo` reports
  `pq_keys: true` (an older backup does not contain the secret).
  `getbalances` reports classical and frozen amounts and the blocks left
  before the switch-off. `-pqkeypool` sets
  how many post-quantum addresses are looked ahead on restore and rescan.
- **Mining.** `getblocktemplate`, `getauxblock` and `createauxblock` follow the
  stage of the block being built. Pools that mine to a locked wallet must
  unlock it once and run `keypoolrefill` before activation (classical keys are
  used from activation until Phase A if they do not). `getauxblock` and
  `createauxblock` replace a template after 60 seconds also when the mempool
  did not change, so that the block time follows the clock.
- **Block database.** The node records that it enforced the post-quantum rules
  and asks for `-reindex` on mainnet and testnet if it ran without them past
  the activation height.
- **Raw transactions and PSBT.** `signrawtransactionwithkey`,
  `signrawtransactionwithwallet`, `combinerawtransaction` and the PSBT RPCs
  keep and check post-quantum witnesses under the rules of the next block.
- **Relay policy.** A post-quantum spend with an annex, a tree of depth 0 or
  a script stack item larger than 80 bytes is not relayed, nor is an unknown
  leaf version. Before activation, a transaction that pays to a witness
  version 2 output is not relayed or mined; this applies on mainnet and
  testnet too, where it is the only relay change.

Public post-quantum test network
--------------------------------

`-chain=pepetestpq` is a public test network with the whole schedule fixed in
its chain parameters: activation at block 300, Phase A at 400 and the
switch-off at 2080. It uses its own message start, ports (P2P 44984, RPC
44985) and data directory, and cannot connect to any other network. Its relay
policy is mainnet's, and CHECKLOCKTIMEVERIFY, CSV and SegWit are active from
block 1. It has no
seed nodes yet; connect with `-addnode` or `-connect`. See the "Public test
network" section of [post-quantum.md](post-quantum.md).

This series adds no MimbleWimble extension block (MWEB).
