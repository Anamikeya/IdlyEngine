"""Bytes of a replication snapshot for N entities, worked out from the wire format (Milestone 12 limits; derived, not
measured). Mirrors engine::net::write_snapshot (Engine/Networking/src/replication.cpp:102-122) and the 2-byte message
type ConnectionManager puts in front (connection_manager.cpp:307-310).

    python -I snapshot_bytes.py [<blob bytes>]

Per entity: varuint id (1 byte below 128, 2 below 16,384, 3 below 2,097,152), kind u8, owner u8, x y z f32, yaw u16,
animation u8, animation time u16, health u8, flags u8 = id + 21 bytes. Header: message type u16, tick u32, input ack
u32, varuint count, varuint blob size, blob.

Limits it is compared with (code):
  - the client reads at most 1,024 entities (replication.h:97, read_snapshot default; replication.cpp:655 uses it);
  - the host's writer holds 256 KiB (replication.cpp:477, 484) and the manager 256 KiB (replication.cpp:58);
  - GNS sends at most 256 KiB/s per connection by default (SendRateMin/Max, csteamnetworkingsockets.cpp:84-85; the
    engine sets neither, gns_transport.cpp:40-48) and its UDP packets carry at most 1,300 bytes
    (steamnetworkingsockets_internal.h:266), so a larger unreliable message is split and lost if any piece is.
"""
import sys


def varuint(n):
    size = 1
    while n >= 0x80:
        n >>= 7
        size += 1
    return size


def snapshot_bytes(n, blob, first_id=1):
    ids = sum(varuint(first_id + i) for i in range(n))
    return 2 + 4 + 4 + varuint(n) + ids + 21 * n + varuint(blob) + blob


def main():
    blob = int(sys.argv[1]) if len(sys.argv) > 1 else 64
    rate = 20  # ReplicationConfig::snapshot_rate default and Dead Signal's (replication.h:46, session.cpp:25)
    print(f"snapshot rate {rate}/s, game blob {blob} bytes, ids from 1 (from 20,000 in the last column)")
    print("entities | bytes | KiB/s per client at 20/s | UDP packets (1,300 B) | over 256 KiB/s GNS rate? | client accepts? | bytes, ids from 20,000")
    for n in [1, 4, 44, 100, 256, 512, 557, 600, 1000, 1024, 1025, 2048, 4096, 8192, 11000, 12000]:
        b = snapshot_bytes(n, blob)
        kib = b * rate / 1024
        print(f"{n} | {b} | {kib:.1f} | {-(-b // 1300)} | {'yes' if kib > 256 else 'no'} | "
              f"{'yes' if n <= 1024 else 'NO (malformed -> client disconnected)'} | {snapshot_bytes(n, blob, 20000)}"
              + (" | host writer full (> 256 KiB)" if b - 2 > 256 * 1024 else ""))


if __name__ == "__main__":
    main()
