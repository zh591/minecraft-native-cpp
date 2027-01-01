import socket
import struct
import threading
import time

def write_varint(v):
    b = bytearray()
    while True:
        if (v & ~0x7F) == 0:
            b.append(v)
            return bytes(b)
        else:
            b.append((v & 0x7F) | 0x80)
            v >>= 7

def read_varint(sock):
    v = 0
    shift = 0
    while True:
        data = sock.recv(1)
        if not data:
            return None
        b = data[0]
        v |= (b & 0x7F) << shift
        if not (b & 0x80):
            break
        shift += 7
    return v

def send_packet(sock, pid, data=b''):
    payload = write_varint(pid) + data
    sock.sendall(write_varint(len(payload)) + payload)

def pack_str(s):
    b = s.encode('utf-8')
    return write_varint(len(b)) + b

def build_test_chunk():
    # Build a 26.2 chunk with 4 sections (minY = 0, height = 64)
    # Section format in 26.2:
    # u16 nonEmptyBlockCount
    # u16 fluidCount
    # PalettedContainer (blocks)
    # PalettedContainer (biomes)
    
    sections_data = bytearray()
    
    # Section 0: Y=0..15 all stone (state 1)
    # SingleValuedPalette: bits=0, value=1 (stone)
    # Biome: bits=0, value=1 (plains)
    sec0 = bytearray()
    sec0 += struct.pack('>HH', 4096, 0) # non-empty, fluid
    sec0 += b'\x00' + write_varint(1)    # block bits=0, stone
    sec0 += b'\x00' + write_varint(1)    # biome bits=0, plains
    sections_data += sec0

    # Section 1: Y=16..31 dirt (state 10)
    sec1 = bytearray()
    sec1 += struct.pack('>HH', 4096, 0)
    sec1 += b'\x00' + write_varint(10)   # dirt
    sec1 += b'\x00' + write_varint(1)
    sections_data += sec1

    # Section 2: Y=32 grass block (state 8), Y=33..47 air (state 0)
    # Indirect palette: 2 entries: 0: air, 1: grass_block
    # bits = 4 (minimum for indirect block palette is 4)
    # entries = 4096. 4096 / (64 / 4) = 4096 / 16 = 256 longs.
    # At Y=0 in section (absolute Y=32): index = y*256 + z*16 + x.
    # For y=0 (i < 256): index is 1 (grass_block). For y >= 1: index is 0 (air).
    sec2 = bytearray()
    sec2 += struct.pack('>HH', 256, 0) # 256 non-air blocks
    # Paletted container:
    # bits = 4
    # palette length = 2: 0 (air), 8 (grass_block)
    sec2 += b'\x04' # bits = 4
    sec2 += write_varint(2) + write_varint(0) + write_varint(8) # palette: [0, 8]
    # 256 longs:
    # each long has 16 entries (4 bits each)
    # for y=0: 256 entries = 16 longs of 0x1111111111111111
    # for y > 0: 240 longs of 0x0
    longs2 = bytearray()
    for _ in range(16):
        longs2 += struct.pack('>Q', 0x1111111111111111)
    for _ in range(240):
        longs2 += struct.pack('>Q', 0)
    sec2 += longs2
    # Biome: bits=0, plains
    sec2 += b'\x00' + write_varint(1)
    sections_data += sec2

    # Section 3: Y=48..63 all air (state 0)
    sec3 = bytearray()
    sec3 += struct.pack('>HH', 0, 0)
    sec3 += b'\x00' + write_varint(0) # air
    sec3 += b'\x00' + write_varint(1) # plains
    sections_data += sec3

    # Now construct LevelChunkWithLight packet (packet ID 45)
    # cx = 0, cz = 0 (int32)
    # heightmaps: VarInt count = 0
    # chunk_data: VarInt size, followed by sections_data
    # block_entities: VarInt count = 0
    # light: empty light masks/arrays
    pkt = bytearray()
    pkt += struct.pack('>ii', 0, 0) # cx=0, cz=0
    pkt += write_varint(0)          # heightmaps count = 0
    pkt += write_varint(len(sections_data)) + sections_data
    pkt += write_varint(0)          # block entities count = 0
    # Light masks & arrays (Sky light mask, Block light mask, etc.)
    # In 26.2 / 1.20+: 6 bitsets for sky/block light:
    for _ in range(6):
        pkt += write_varint(0)
    return pkt

def handle_client(sock):
    print("[Server] Client connected")
    try:
        # Handshake
        l = read_varint(sock)
        pid = read_varint(sock)
        proto = read_varint(sock)
        host_len = read_varint(sock)
        sock.recv(host_len)
        port = struct.unpack('>H', sock.recv(2))[0]
        next_state = read_varint(sock)
        print(f"[Server] Handshake: proto={proto}, next_state={next_state}")

        if next_state == 2: # Login
            l = read_varint(sock)
            pid = read_varint(sock)
            user_len = read_varint(sock)
            username = sock.recv(user_len).decode('utf-8', errors='ignore')
            # read uuid
            uuid = sock.recv(16)
            print(f"[Server] Login start: {username}")

            # Send Login Success (packet 2 in Login)
            # UUID (16 bytes) + Username + 0 properties
            login_succ = uuid + pack_str(username) + write_varint(0)
            send_packet(sock, 2, login_succ)

            # Wait for Login Acknowledged (packet 3 in Login)
            l = read_varint(sock)
            pid = read_varint(sock)
            print(f"[Server] Login ack, switching to Configuration (pid={pid})")

            # Configuration state
            # Send Finish Configuration (packet 3 in Config)
            time.sleep(0.05)
            send_packet(sock, 3)

            # Read client config packets until Acknowledge Finish Configuration (packet 3)
            while True:
                l = read_varint(sock)
                pid = read_varint(sock)
                data = sock.recv(l - 1) if l > 1 else b''
                print(f"[Server Config] received pid={pid}")
                if pid == 3: # Client Acknowledge Finish Configuration -> Switch to Play!
                    break

            print("[Server] Entering Play state!")
            # Play State:
            # Send Login Game (packet 49 / 0x31)
            # entity_id: i32, is_hardcore: bool, dimensions: count + names, max_players: VarInt,
            # view_dist: VarInt, sim_dist: VarInt, reduced_debug: bool, respawn_screen: bool,
            # do_limited_crafting: bool, dimension_type: VarInt, dimension_name: str, hashed_seed: i64,
            # game_mode: u8, prev_gamemode: i8, is_debug: bool, is_flat: bool, death_loc: opt, portal_cooldown: VarInt, sea_level: VarInt
            login_pkt = bytearray()
            login_pkt += struct.pack('>i', 1) # entity_id = 1
            login_pkt += b'\x00'             # is_hardcore = false
            login_pkt += write_varint(1) + pack_str("minecraft:overworld") # dimensions
            login_pkt += write_varint(20)    # max_players
            login_pkt += write_varint(10)    # view_dist
            login_pkt += write_varint(10)    # sim_dist
            login_pkt += b'\x00'             # reduced_debug = false
            login_pkt += b'\x01'             # show_death_screen = true
            login_pkt += b'\x00'             # do_limited_crafting = false
            login_pkt += write_varint(0)     # dimension_type = 0
            login_pkt += pack_str("minecraft:overworld")
            login_pkt += struct.pack('>Q', 123456789) # hashed_seed
            login_pkt += b'\x01'             # gamemode = 1 (creative)
            login_pkt += b'\xff'             # prev_gamemode = -1
            login_pkt += b'\x00'             # is_debug = false
            login_pkt += b'\x00'             # is_flat = false
            login_pkt += b'\x00'             # has_death_location = false
            login_pkt += write_varint(0)     # portal_cooldown = 0
            login_pkt += write_varint(63)    # sea_level = 63
            send_packet(sock, 49, login_pkt)

            time.sleep(0.05)

            # Send Player Position (packet 72 / 0x48)
            # tid: VarInt, x, y, z, vx, vy, vz (doubles), yaw, pitch (floats), flags: i32
            pos_pkt = bytearray()
            pos_pkt += write_varint(1) # tid = 1
            pos_pkt += struct.pack('>dddddd', 8.5, 34.0, 8.5, 0.0, 0.0, 0.0) # player standing on grass at Y=34
            pos_pkt += struct.pack('>ff', 0.0, 15.0) # yaw = 0 (looking South), pitch = 15 deg down
            pos_pkt += struct.pack('>i', 0) # flags = absolute
            send_packet(sock, 72, pos_pkt)

            time.sleep(0.05)

            # Send LevelChunkWithLight (packet 45 / 0x2D)
            chunk_pkt = build_test_chunk()
            send_packet(sock, 45, chunk_pkt)
            print("[Server] Sent test chunk (0, 0) with Bedrock/Stone/Dirt/Grass terrain!")

            # Keep server connection alive while client runs
            while True:
                l = read_varint(sock)
                if l is None:
                    break
                pid = read_varint(sock)
                d = sock.recv(l - 1) if l > 1 else b''
                # Ping / Pong
                if pid == 28: # Ping
                    send_packet(sock, 44, d)
        
    except Exception as e:
        print(f"[Server] Connection error: {e}")
    finally:
        sock.close()
        print("[Server] Client disconnected")

def run_server():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('127.0.0.1', 25525))
    s.listen(1)
    print("[Server] Listening on 127.0.0.1:25525 ...")
    while True:
        client, addr = s.accept()
        t = threading.Thread(target=handle_client, args=(client,), daemon=True)
        t.start()

if __name__ == '__main__':
    run_server()
