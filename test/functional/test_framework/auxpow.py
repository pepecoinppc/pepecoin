#!/usr/bin/env python3
# Copyright (c) 2014 Daniel Kraft
# Copyright (c) 2015-2020 The Dogecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Pepecoin: build scrypt AuxPoW proofs for the merge-mining RPCs (from v1.1.0's qa/rpc-tests)."""

import hashlib

from .messages import ltc_scrypt


def reverse_hex(data):
    return bytes.fromhex(data)[::-1].hex()


def double_hash_hex(data):
    return reverse_hex(hashlib.sha256(hashlib.sha256(bytes.fromhex(data)).digest()).hexdigest())


def scrypt_pow_hex(header_hex):
    return reverse_hex(ltc_scrypt.getPoWHash(bytes.fromhex(header_hex)).hex())


def compute_auxpow(block_hash, target, ok, parent_chain_id=0):
    """An auxpow (hex) that solves (ok) or does not solve the block for the big-endian hex target.

    The parent block carries parent_chain_id in its version (a Litecoin parent has 0); a parent with the
    merge-mined chain's own ID is refused."""
    coinbase = "fabe" + (b"m" * 2).hex() + block_hash + "01000000" + "00" * 4
    vin = "01" + "00" * 32 + "ff" * 4 + "%02x" % (len(coinbase) // 2) + coinbase + "ff" * 4
    tx = "01000000" + vin + "00" + "00" * 4
    tx_hash = double_hash_hex(tx)
    header = bytearray.fromhex("0100" + "%02x" % parent_chain_id + "00" + "00" * 32 + reverse_hex(tx_hash) + "00" * 12)
    while True:
        assert header[79] < 255
        header[79] += 1
        pow_hash = scrypt_pow_hex(header.hex())
        if (ok and pow_hash < target) or (not ok and pow_hash > target):
            break
    parent_hash = double_hash_hex(header.hex())
    return tx + parent_hash + "00" + "00" * 4 + "00" + "00" * 4 + header.hex()
