# The opentruck protocol, version 1

What the opentruck client and server send each other. This is enough to write your own client, bot or server list without
reading our code. The code is [otp.h](otp.h), and if this page and that file disagree, the file is right.

- [Promise](#promise)
- [Packets](#packets)
- [Asking a server about itself](#asking-a-server-about-itself)
- [Joining](#joining)
- [Every message](#every-message)
- [Limits](#limits)

## Promise

As long as the version byte is 1:

- A message keeps its number and its meaning, and a number is never used for something else.
- The fields listed here keep their place, type and unit.
- New things go at the end of a message, or in a new message.

That only works if your program plays along:

- Ignore messages you don't know.
- Read what you know and ignore extra bytes after it.
- Fields marked "newer" can be missing. Check the length before you read one.
- Ignore flags and rule numbers you don't know.
- Send 0 in reserved fields.

A change that breaks any of this gets version 2. A server that only speaks 2 answers a version 1 `JOIN` with a version 1
`REFUSE`, reason 1.

The parts about AI traffic and accessories carry data straight from the game. Their layout is covered by this, but what's in them
can change when the game does.

## Packets

UDP, port 42870 unless the host picked another. One message per packet, 1200 bytes at most with the header. Numbers are
little-endian with no padding between fields. Text is UTF-8 without a zero at the end, and its length comes first.

Every packet starts with this:

`header`, 12 bytes:

| Field | Type | |
|---|---|---|
| `magic` | u16 | 0x544F, the bytes `O` `T` |
| `version` | u8 | 1 |
| `type` | u8 | The [message](#every-message) |
| `seq` | u32 | Goes up by one with every packet you send. It can wrap around |
| `player` | u16 | From you: your id, 0 until you have one. From the server: the player it's about, 0 for nobody |
| `reserved` | u16 | 0 |

Anything else is dropped without an answer. When the server passes on another player's packet it keeps their `seq`, so compare
`seq` per player, not per connection.

Types used below: `u8` to `u64` and `i8` to `i32` are whole numbers, `f32` and `f64` are floats, `[n]` means n of them in a row.

UDP loses packets, and there's no general resend. Most of what the server knows is sent again every 5 seconds, so a lost packet
heals by itself. Where it doesn't work like that, the message says so.

**Units.** Positions are the game's world metres: x goes east, y up, z south. Rotations are quaternions in the order w, x, y, z.
Forward is -z. Colours are 0xRRGGBB.

**Tokens.** Companies, cities and cargo are packed into a u64, the way the game does it. Up to 12 characters, 0-9 are 1 to 10, a-z
are 11 to 36, `_` is 37. The value is the sum of each character times 38 to the power of its position, starting at 0.

## Asking a server about itself

Send `INFO_REQ` with any `token`. You don't have to join. The server sends back `INFO` with the same token. It answers about ten a
second per address, together with joins.

This is a whole program:

```python
import socket, struct

s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(2)
s.sendto(struct.pack("<HBBIHHI", 0x544F, 1, 0x08, 1, 0, 0, 1234), ("play.opentruck.xyz", 42870))
body = s.recv(1200)[12:]
token, version, players, slots, name_len = struct.unpack_from("<IHBBB", body)
print(body[9:9 + name_len].decode(), f"{players}/{slots}")
```

## Joining

1. Send `JOIN` once a second until something comes back. After five tries, slow down.
2. `WELCOME` has your player id in the header. Use it in every packet from now on. `REFUSE` says why not.
3. `AUTH_CHALLENGE` comes right after. Answer with `AUTH_PROOF`, or the server drops you after 10 seconds.
4. The server sends who's on, the time, weather, props, jobs and so on.
5. Send `STATE` as often as `WELCOME` said, or `KEEPALIVE` once a second if you have nothing to say. Both sides give up after 5
   seconds of silence.
6. Send `LEAVE` when you go. If you just stop, the others see you for another 5 seconds.

These steps are the old login. It still works on most servers, but use the [secure login](#secure-login) if you can: hosts can turn
the old one off.

If the server goes quiet, join again with the same `nonce`. If it still knows you, you keep your id. From a new address you also
have to answer a new `AUTH_CHALLENGE` with the same key. Until then the server keeps talking to the old one.

You don't have to send `STATE`. Without it you're on the player list and in chat, but nobody sees a truck.

### Player keys

A player is an EdDSA key pair that their program makes once. It's Monocypher's `crypto_eddsa`, which uses BLAKE2b. That's **not**
Ed25519, which uses SHA-512, so a normal Ed25519 library makes signatures the server refuses.

Sign the text `opentruck-auth-v1` (17 bytes) followed by the 32 bytes of the challenge.

Bans, roles and money belong to the **key id**: the first 8 bytes of BLAKE2b-256 of the public key, written as 16 hex digits. You
never send it, the server works it out.

A host can turn keys off with `--auth optional`. Then you're in right after `WELCOME`.

### Secure login

In the old login your signature only covers the server's challenge. A bad server can pass on the challenge of another server and be
you there, and nothing after the login is protected. The secure login fixes both. Both sides make a key for this one session, both
sign everything that was said, and after that every packet is encrypted and has a tag.

1. Send `JOIN` with flags 2 and 4 in `join_flags`, then `secure_join`: a new X25519 public key and a cookie of zeros.
2. `SECURE_RETRY` brings a cookie. Send the same `JOIN` again with it.
3. `SECURE_HELLO` brings the server's X25519 key, its lasting key and its signature. Check the signature. If you know this server from
   before, check that the lasting key is still the same, and stop if it isn't. Flag 1 in `hello_flags` says that the packets after the
   login are encrypted.
4. Send `SECURE_AUTH`. If no `WELCOME` comes back, send the same bytes again, always without a tag, even if you could already open other packets.
5. `WELCOME` comes sealed, like everything after it, and everything you send has to be sealed too. Now remember the server's key.

An older server doesn't know the flag and answers with a plain `WELCOME`. Never take that from a server that did a secure login with
you: somebody on the way could be hiding it. With any other server ask the player first, and remember the answer for that server. Who
signs an old challenge for a bad server lets it in on other servers that still have the old login. The opentruck client calls it an
"Old server" and asks once.

For the same reason never answer an `AUTH_CHALLENGE` in a secure session, sealed or not. A server never sends one there.

The hash is BLAKE2b everywhere, signatures are the same EdDSA as [player keys](#player-keys), `NUL` is one zero byte.

- **Transcript** (64 bytes): the hash of `opentruck-secure-v1` NUL, the u16 length of your `JOIN` body, that body with the cookie as
  zeros, and the `SECURE_HELLO` body after `sig`, all of it, also bytes you don't know.
- The server signs `opentruck-secure-v1 server` NUL and the transcript. You sign `opentruck-secure-v1 client` NUL and the transcript.
- **Secret** (64 bytes): the hash with the transcript as its key, over the X25519 result, your X25519 key and the server's. Stop if the
  X25519 result is all zeros.
- **A key for something** (32 bytes): the hash with the secret as its key, over the name of the key, NUL, and for the packet keys 64
  more bytes: the hash of the transcript and the whole `SECURE_AUTH` body.
- The key named `client auth` encrypts `SECURE_AUTH` with XChaCha20-Poly1305 (Monocypher's `crypto_aead_lock`), a nonce of zeros and the
  transcript as additional data. Use it once.
- `client to server` and `server to client` are the packet keys.

**Sealed packets** end with 20 more bytes: a u32 counter and a 16 byte tag. The counter starts at 1 and goes up by one with every packet
to the other side, also for repeats. The nonce is the counter, then 20 zeros.

- **Encrypted**: `crypto_aead_lock` encrypts everything between the header and the counter, and makes the tag. The additional data is the
  header and the counter, 16 bytes.
- **Not encrypted**: the tag is the one for an empty text, with the packet and the counter as additional data.

It's encrypted when you sent flag 4 in `join_flags` and the server answered with flag 1 in `hello_flags`. Without `hello_flags` it's an
older server that can't. Both sides signed both flags, so nobody on the way can turn it off.

Drop a packet with a wrong tag, and one whose counter you had already. Packets overtake each other, so keep track of the last 2048
counters instead of only the newest. After 4294967295 packets, join again.

Anybody on the way still sees your `JOIN` with your name, the header of each packet with its type, and how big it is. The server reads
everything, chat too. What it passes on to players with the old login isn't encrypted on the way to them.

A sealed packet still has at most 1200 bytes, which leaves 1168 for the body. The server has to pass on fuller ones from players with the
old login. Those come in two `SPLIT` messages.

Once a player key did a secure login on a server, that server refuses the old login for it.

### Recovery key

A player key can get lost or stolen. A recovery key is a second key pair that says which player key is the right one. The player keeps
a code for it on paper. Their PC only keeps the signed statement, so a stolen PC or player key can't make another one.

- **Code**: 20 random bytes in Crockford's base32, 32 digits. Then 4 check digits: BLAKE2b with 4 bytes as the result and the text
  `check` as its key, over the 20 bytes, and the lowest 5 bits of each byte. Shown in groups of four.
- **Recovery key**: the EdDSA key pair for a seed of 32 bytes, BLAKE2b with the 20 bytes as its key over `opentruck-recovery-code-v1` NUL.
- **Statement**: the recovery key signs `opentruck-recovery-v1` NUL, the public player key and a u64 unix time.

Send the statement as `RECOVERY_SET` after every secure login on a server that has flag 2 in `WELCOME`. The server does one of these:

- It knows no recovery key for you: it remembers this one.
- It knows this one for you: nothing changes.
- It knows it for another player: your key takes over their account, with the roles, money, bans and everything else. The old key gets
  refused from then on. Join again.
- It knows another recovery key for you: nothing changes. The host decides.

A statement has to be newer than the last one the server took, so an old key can't come back. A server only lets go of an account by
itself when it has known the recovery key for 14 days (the host can change that). Before that the host has to allow it, because a thief
could have been the first to send one. If two different ones come in that time, it's always up to the host.

For everyone else the key id of an account stays the first one.

The recovery key is the same on every server, so hosts who compare notes can see that two accounts are the same person. So is the
player key.

### Device key

A role is only as safe as the player key, and that's a file people can copy. With `--staff-devices on` a role counts for nothing until the
host allowed the PC. Such a server has flag 8 in `WELCOME`. The device key is an EdDSA key pair that a client makes once per PC and
never exports:

- **Secret**: 32 random bytes, kept like the player key but not in its backup.
- **Seed** of the key for a server: BLAKE2b with 32 bytes as the result and the secret as its key, over `opentruck-device-key-v1` NUL and
  the server's public key. So two servers can't tell that you are on the same PC.
- **Signature**: over `opentruck-device-v1` NUL and the 64 byte transcript of the [secure login](#secure-login).

Send `DEVICE` after every secure login there. Without it you can play, only your role doesn't count.

### Passwords

A server with a password sets flag 1 in `INFO`. To join it:

- Set flag 1 in `join_flags`. Without it you get `REFUSE` with reason 5.
- The challenge then has 16 more bytes, the salt.
- Make a 32 byte key from the password with Argon2id: 8192 KB, 3 passes, 1 lane, that salt.
- Take BLAKE2b with that key and a 32 byte result over `opentruck-password-v1`, the challenge and your public key. Put it after the
  signature in `AUTH_PROOF`.

With the secure login, the salt, the KB and the passes are in `SECURE_HELLO`, and the first 32 bytes of the transcript take the place of
the challenge. The result goes into `SECURE_AUTH`. Servers ask for 65536 KB and 3 passes. Refuse less KB, and more than you want to spend.

A password is 1 to 64 plain ASCII characters. Five wrong ones close the server to your address for ten minutes. The password only
guards joining. It has nothing to do with the encryption of the packets.

A proof of 32 zeros is the same as none: you get the refusal, but it doesn't count as a wrong password.

Whoever sees the old login with a password can try out passwords at home. With the secure login only the server you log in to can. Once
you know a server's key that's the real one. On your first join it could be somebody who takes its place, so compare the key with the
host if that matters to you, and don't use a password that you have somewhere else. The opentruck client sends a proof with the secure
login only.

## Every message

"Up" is client to server, "down" is server to client.

### 0x01 JOIN (up)

`join_body`, 7 bytes, then the name, then newer: u8 game, u8 `join_flags`, with flag 2 `secure_join`

| Field | Type | |
|---|---|---|
| `nonce` | u32 | Random, stays the same until your program restarts. Not 0 |
| `proto` | u16 | 1 |
| `name_len` | u8 | 1 to 32 bytes, no control characters |

Game: 0 = American Truck Simulator, 1 = Euro Truck Simulator 2, missing = 0. It has to match the server's. `join_flags`: 1 = I can
do passwords, 2 = [secure login](#secure-login), 4 = with 2: I can encrypt the packets after it.

`secure_join`, 48 bytes:

| Field | Type | |
|---|---|---|
| `session_key` | u8[32] | X25519 public key, new for every login |
| `cookie` | u8[16] | From `SECURE_RETRY`, zeros before that |

### 0x02 WELCOME (down)

`welcome_body`, 5 bytes. The header has your id.

| Field | Type | |
|---|---|---|
| `state_hz` | u16 | How many `STATE` a second the server wants, 1 to 60 |
| `timeout_ms` | u16 | Silence after which you're gone |
| `max_players` | u8 | |

Then newer: u32 of what this server can do. 1 = `PROP_ACK`, 2 = `RECOVERY_SET`, 4 = `PING`, 64 = `MENU_HELLO`.

### 0x03 REFUSE (down)

u8 reason, then newer: u8 length and a text for the player.

1 = other protocol version, 2 = full, 3 = bad name, 4 = banned, 5 = not now (kicked, not on the allowlist, too many from your
address, no key), 6 = the server runs the other game, 7 = password missing or wrong. Don't try again by yourself, except after 2.

### 0x04 LEAVE (up)

Empty.

### 0x05 KEEPALIVE (both)

Empty.

### 0x06 PLAYER_ADD (down)

u8 length and the player's name. The header says who. When you join, when they join, and again every 5 seconds.

### 0x07 PLAYER_REMOVE (down)

u8 reason, then for 4 and 5 newer: u8 length and text. 0 = left, 1 = timed out, 2 = joined again, 3 = server stopping, 4 = kicked,
5 = banned. With your own id it's about you, so stop.

### 0x08 INFO_REQ (up, without joining)

`info_req_body`, 4 bytes

| Field | Type | |
|---|---|---|
| `token` | u32 | Anything, comes back in `INFO` |

Fill it up with zeros to 240 bytes. A shorter request still works, but if you send more than ten in ten seconds the description is missing.

### 0x09 INFO (down)

`info_body`, 9 bytes, then the name, then newer: u8 game, u8 `info_flags`, u8 `server_mode`, u8 length and the
description, then newer: u32 `info_more`

| Field | Type | |
|---|---|---|
| `token` | u32 | Yours |
| `proto` | u16 | The server's protocol version |
| `players` | u8 | |
| `max_players` | u8 | |
| `name_len` | u8 | 0 to 64 |

`info_flags`: 1 = password, 2 = allowlist, 4 = AI traffic, 8 = sends client plugins, 16 = fatigue, 32 = fines, 64 = fuel, 128 =
speed limiter. `server_mode`, picked by the host: 0 = none, 1 = freeroam, 2 = convoy, 3 = company, 4 = roleplay.
`info_more`: 1 = has the [secure login](#secure-login), 2 = takes no other.

### 0x0A PING (up)

`ping_body`, 6 bytes, every two seconds on a server with flag 4 in `WELCOME`

| Field | Type | |
|---|---|---|
| `time` | u32 | Your clock, comes back in `PONG` |
| `ms` | u16 | The ping you measured last, 65535 if you have none yet |

### 0x0B PONG (down)

u32 `time` from your `PING`.

### 0x0C PINGS (down)

u8 count, then that many `ping_entry`, 4 bytes each. Comes every two seconds if you send `PING`, with everyone who has one.

| Field | Type | |
|---|---|---|
| `player` | u16 | |
| `ms` | u16 | What they measured themselves |

### 0x10 STATE (up, passed on)

`state_body`, 73 bytes, then `trailer_pose` with flag 2, `state_extras` with flag 8 and `state_drive` with flag 16, in that order.
With flag 32 (only next to flag 2) a u8 count, 1 or 2, and a `trailer_pose` for each trailer behind the first one. Older programs stop
reading before that. Ours doesn't send or draw those yet.

| Field | Type | |
|---|---|---|
| `time_ms` | u32 | Your clock. Others use it to space your positions, it doesn't have to match anything |
| `flags` | u8 | 1 = paused, 2 = has a trailer, 4 = the position is valid, 8 = extras, 16 = drive, 32 = more trailers |
| `pos` | f64[3] | |
| `q` | f32[4] | |
| `vel` | f32[3] | Metres per second, world directions |
| `steer` | f32 | -1 to 1 |
| `speed` | f32 | Metres per second, negative in reverse |
| `rpm` | f32 | 0 = unknown |
| `acc_hash` | u32 | The hash of your truck's current `ACCESSORIES` |

`trailer_pose`, 40 bytes

| Field | Type | |
|---|---|---|
| `pos` | f64[3] | |
| `q` | f32[4] | |

`state_extras`, 5 bytes

| Field | Type | |
|---|---|---|
| `lights` | u32 | The game's lamp bits as they are |
| `horns` | u8 | 1 = horn, 2 = air horn, while they're held |

`state_drive`, 16 bytes

| Field | Type | |
|---|---|---|
| `throttle` | u8 | 0 to 255 |
| `brake` | u8 | |
| `clutch` | u8 | |
| `gear` | i8 | Negative = reverse, 0 = neutral |
| `truck_box` | i16[3] | Centimetres from the truck's position: back, front, half the width. All 0 = unknown |
| `trailer_box` | i16[3] | The same for the trailer |

A packet with broken numbers (NaN, infinity) is dropped. For a truck that hasn't moved in 10 seconds, the server passes on one about
every 2.2 seconds, so don't remove a player over a short gap. Ours waits 15 seconds.

### 0x11 ACCESSORIES (up, passed on and kept for newcomers)

What a truck or trailer is made of. `acc_head`, 8 bytes, then `count` times u8 length and text

| Field | Type | |
|---|---|---|
| `hash` | u32 | Has to change when the list changes. We use FNV-1a |
| `kind` | u8 | 0 = truck, 1 = trailer, 2 and 3 = the trailers behind it. Send 2 and 3 only when `WELCOME` has flag 16 |
| `part` | u8 | A long list is split over several packets, this is part 0, 1, ... |
| `parts` | u8 | How many there are, up to 32 |
| `count` | u8 | Texts in this packet |

A text is a game file, `/def/....sii`, up to 160 characters. After it there can be fields, `;key=value`. The whole text is 223 bytes
at most and the list has at most 128. The first one is the truck or trailer itself.

| Key | On | Value |
|---|---|---|
| `o` | wheels | Which axle, 0 to 63 |
| `p` | paint jobs | Six colours as 36 hex digits: mask red, green, blue, flake, flip, base |
| `k` | cargo | Its name, like `cargo.frozen_food` |
| `s` | cargo | Seed, hex |
| `m` | cargo | Three numbers, 0 to 31 |
| `h` | cargo | Three hook angles |
| `u` | cargo | Units |
| `n` | cargo | How many models |
| `d` | cargo | Three sizes in metres |

Send it when you join, on a change, and every 5 seconds. Older servers take 24 packets at once and then 3 a second, so send a list
that's longer than that more slowly instead of in one go. A list with anything else in it is refused, and after three different bad ones
you're kicked. Unknown keys are fine.

### 0x12 WORLD_TIME (both)

`world_time_body`, 12 bytes

| Field | Type | |
|---|---|---|
| `day_secs` | f64 | Seconds since midnight in the game, below 86400 |
| `rate` | f32 | Game seconds per real second |

Every 5 seconds and on a change. You can send yours, but the server only uses it if it has no time yet.

### 0x13 WEATHER (down)

`weather_body`, 6 bytes, then newer: `weather_sky`

| Field | Type | |
|---|---|---|
| `bad` | u8 | 1 = rain or snow |
| `seq` | u8 | Changes with every new weather |
| `remaining` | f32 | Seconds until the next one |

`weather_sky`, 5 bytes

| Field | Type | |
|---|---|---|
| `seed` | u32 | Picks the sky, the same one for everyone |
| `flag` | u8 | Belongs to the seed |

### 0x14 PROP_SET (both)

`prop_body`, 62 bytes, then the model's path, then `prop_attach` with flag 1

| Field | Type | |
|---|---|---|
| `id` | u32 | 0 to ask for a new one, the server gives it an id |
| `pos` | f64[3] | |
| `q` | f32[4] | |
| `look` | u64 | Token, 0 = default |
| `variant` | u64 | Token, 0 = default |
| `flags` | u8 | 1 = attached, 2 to 8 = light mode, 16 = solid |
| `path_len` | u8 | 1 to 160, like `/model/...pmd` |

The light mode is `(flags & 14) >> 1`: 0 = as the model does it, 1 = on, 2 = off, 3 = with the headlights, 4 = when they're off, 5 =
with the beacons, 6 = when those are off. The last four only do something on a vehicle.

`prop_attach`, 32 bytes

| Field | Type | |
|---|---|---|
| `player` | u16 | Whose vehicle. The prop goes when they leave |
| `part` | u8 | 1 = truck, 2 = cabin, 3 = trailer |
| `pad` | u8 | 0 |
| `off` | f32[3] | Metres in that part's directions, 30 at most |
| `q` | f32[4] | Relative to it |

The host decides who may place props. If you may not, you get a chat line and the prop as it was.

When you ask for a new one and `WELCOME` said 1, you can end the message with a u32 number of your own, not 0. Send the same again
until `PROP_ACK` has it. You get one prop for it, however often it arrives. Use another number for the next prop.

### 0x15 PROP_REMOVE (both)

`prop_remove_body`, 4 bytes

| Field | Type | |
|---|---|---|
| `id` | u32 | 0 = all of them |

### 0x16 PROP_LIST (down)

u16 count and that many u32 ids, every 5 seconds. Drop the props that aren't in it.

### 0x17 PROP_LAYOUT (up)

`layout_body`, 2 bytes, then the name

| Field | Type | |
|---|---|---|
| `op` | u8 | 1 = save, 2 = load, 3 = list, 4 = delete |
| `name_len` | u8 | 1 to 32 of A-Z a-z 0-9 _ -, 0 for a list |

The answer is a `SERVER_TEXT`.

### 0x18 SERVER_TEXT (down)

u8 length and a text for this player, 200 bytes at most.

### 0x19 TRAFFIC_CREATE (up, passed on)

A new AI car. `traffic_create_body`, 6 bytes, then `count` times u8 length and a `/def/....sii` path

| Field | Type | |
|---|---|---|
| `car` | u32 | Your own number for it, not 0 |
| `type` | u8 | The game's traffic type |
| `count` | u8 | 8 at most |

Then newer, each only if the ones before are there: u8 length and the car's name (like `traffic.magnum`), u8 length and its trailers,
u16 variant, u32 seed, i16[3] offset of its physics body in millimetres (0 = not known), u64 cargo token. Sent again every 5 seconds.

Only the traffic owner may send this and the other `TRAFFIC_` messages, see `TRAFFIC_OWNER`.

### 0x1A TRAFFIC_STATE (up, passed on)

`traffic_state_head`, 5 bytes, then `count` times `traffic_car`, then newer: u16 how many AI cars your game has. Ten times a second,
up to 39 cars per packet, 38 in a secure session.

| Field | Type | |
|---|---|---|
| `time_ms` | u32 | Your clock |
| `count` | u8 | |

`traffic_car`, 30 bytes

| Field | Type | |
|---|---|---|
| `car` | u32 | |
| `pos` | i32[3] | Centimetres |
| `q` | i16[4] | Times 32767 |
| `speed` | u16 | Centimetres per second |
| `lights` | u32 | The game's lamp bits: 0x03 headlights, 0x20 brake, 0x40 and 0x80 blinkers |

### 0x1B TRAFFIC_REMOVE (up, passed on)

`traffic_remove_head`, 3 bytes, then `count` times u32 car

| Field | Type | |
|---|---|---|
| `flags` | u8 | 1 = all your cars |
| `count` | u16 | |

### 0x1C TRAFFIC_OWNER (both)

Down, when you join, on a change and every 5 seconds: u16 id of the player whose traffic is shown (0 = nobody), then newer, each only
if the ones before are there:

- u8 traffic: 0 = as your game does it, 1 = keep your own AI traffic off
- u8 how to show other players: 0 = your choice, 1 = clones, 2 = rv, which is the normal one
- u16 `STATE` per second, replaces the one from `WELCOME`
- u8 flags: 1 = everyone sends their own cars, not only the owner

Up, as the answer: u8 what you can do. 1 = show cars from several players, 2 = hand cars over and take them.

### 0x1D TRAFFIC_LANE (up, passed on)

Where the cars are on the road, twice a second. Only when everyone shares traffic. `traffic_lane_head`, 5 bytes, then `count` times
`traffic_lane_car`

| Field | Type | |
|---|---|---|
| `time_ms` | u32 | The same clock as `TRAFFIC_STATE` |
| `count` | u8 | 62 at most, 61 in a secure session |

`traffic_lane_car`, 19 bytes

| Field | Type | |
|---|---|---|
| `car` | u32 | |
| `item` | u64 | The game's id of the road or crossing |
| `lane` | u16 | |
| `kind` | u8 | |
| `dist` | f32 | Metres along the lane |

### 0x1E TRAFFIC_HANDOVER (both)

`traffic_handover_body`, 11 bytes

| Field | Type | |
|---|---|---|
| `op` | u8 | 0 = please take this car (down), 1 = done (up, passed on), 2 = no (up) |
| `from` | u16 | The player who has it now |
| `car` | u32 | Their number for it |
| `new_car` | u32 | Done: your number for it. Otherwise 0 |

A repeated offer means your answer got lost: say done again with the same number if you took the car. Done can come more than once, too.

### 0x1F TRAFFIC_TRAILERS (up, passed on)

`traffic_trailers_head`, 5 bytes, then per car: u32 car, u8 n (1 to 3), n times `traffic_trailer_pose`

| Field | Type | |
|---|---|---|
| `time_ms` | u32 | The same as in the `TRAFFIC_STATE` it goes with |
| `count` | u8 | Cars |

`traffic_trailer_pose`, 20 bytes

| Field | Type | |
|---|---|---|
| `pos` | i32[3] | Centimetres |
| `q` | i16[4] | Times 32767 |

### 0x20 PROP_ACK (down)

`prop_ack_body`, 8 bytes

| Field | Type | |
|---|---|---|
| `request` | u32 | Your number |
| `id` | u32 | The new prop, 0 if it was refused |

### 0x30 JOB_POST (down)

`job_body`, 47 bytes, when you join, when it's posted and every 10 seconds. Ignore a job you have.

| Field | Type | |
|---|---|---|
| `id` | u32 | |
| `src_company` | u64 | Token, like the next four |
| `src_city` | u64 | |
| `dst_company` | u64 | |
| `dst_city` | u64 | |
| `cargo` | u64 | |
| `hours` | u16 | How long it's on offer, in game hours |
| `urgency` | u8 | 0 to 2 |

Then a u32, what the server pays on top of the game's own pay. Older servers don't send it.

### 0x31 JOB_REMOVE (down)

u32 job id, 0 = all.

### 0x32 JOB_LIST (down)

u16 count, then a u32 id for each job you can have, together with the repeat every 10 seconds. A job of yours that's missing in two
lists in a row is gone, you missed the `JOB_REMOVE`. A server with more than 291 jobs doesn't send it.

### 0x33 JOB_REPORT (up)

`job_report_body`, 62 bytes. Only when `WELCOME` has flag 32. Send the job you're on when you join and when it changes, and every
delivered or cancelled one. One at a time, again every second until its `JOB_REPORT_ACK`.

| Field | Type | |
|---|---|---|
| `seq` | u32 | Goes up by one with each report. Start from the clock, the server skips numbers it had |
| `kind` | u8 | 0 = no job now, 1 = on this one, 2 = delivered, 3 = cancelled |
| `src_company` | u64 | Token, like the next four. All 0 without a job |
| `src_city` | u64 | |
| `dst_company` | u64 | |
| `dst_city` | u64 | |
| `cargo` | u64 | |
| `km` | f32 | Planned, or driven when it's delivered |
| `money` | i64 | The game's own pay, or the penalty when it's cancelled |
| `damage` | f32 | Of the cargo when it's delivered, 0 to 1 |
| `loaded` | u8 | 1 = the cargo is on the trailer |

### 0x34 JOB_REPORT_ACK (down)

u32 `seq` of the report.

### 0x35 GPS_SET (down)

`gps_set_body`, 21 bytes, sent three times.

| Field | Type | |
|---|---|---|
| `seq` | u32 | The same as last time = you have it already |
| `on` | u8 | 1 = set the GPS to this place, 0 = clear the route |
| `x` | f64 | |
| `z` | f64 | |

### 0x40 AUTH_CHALLENGE (down)

32 random bytes, then with a password: the 16 byte salt. Sent again until your proof arrives. See [Player keys](#player-keys).

### 0x41 AUTH_PROOF (up)

`auth_proof_body`, 96 bytes, then with a password: the 32 byte [proof](#passwords)

| Field | Type | |
|---|---|---|
| `key` | u8[32] | Your public key |
| `sig` | u8[64] | |

### 0x42 PLAYER_ROLE (down)

`role_body`, 9 bytes, then the role's name. When you join, on a change and every 10 seconds.

| Field | Type | |
|---|---|---|
| `role_rgb` | u32 | |
| `name_rgb` | u32 | 0xFFFFFFFF = normal |
| `role_len` | u8 | 0 to 24, 0 = no role |

### 0x43 SECURE_RETRY (down)

A 16 byte cookie for your next `JOIN`. It works for about a minute and only from your address. See [Secure login](#secure-login).

### 0x44 SECURE_HELLO (down)

`secure_hello_body`, 149 bytes, newer servers may send more

| Field | Type | |
|---|---|---|
| `sig` | u8[64] | |
| `session_key` | u8[32] | X25519 public key, new for every login |
| `server_key` | u8[32] | The server's lasting public key |
| `password_salt` | u8[16] | |
| `password_kb` | u32 | 0 = no password |
| `password_passes` | u8 | |

Then newer: u8 `hello_flags`. 1 = the packets after this login are encrypted, only if you sent flag 4 in `join_flags`.

### 0x45 SECURE_AUTH (up)

A 16 byte tag, then the encrypted `secure_identity`, 128 bytes:

| Field | Type | |
|---|---|---|
| `key` | u8[32] | Your public key |
| `sig` | u8[64] | |
| `password` | u8[32] | The [proof](#passwords), zeros without a password |

### 0x46 SPLIT (both)

`split_head`, 6 bytes, then that part of the packet, starting with its header

| Field | Type | |
|---|---|---|
| `id` | u32 | The same in both parts, another one for every packet |
| `part` | u8 | 0 or 1 |
| `parts` | u8 | 2 |

Only in secure sessions. The packet has no seal of its own, the two messages have.

### 0x47 RECOVERY_SET (up)

`recovery_set_body`, 104 bytes. See [Recovery key](#recovery-key).

| Field | Type | |
|---|---|---|
| `recovery_key` | u8[32] | The public one |
| `made` | u64 | Unix time |
| `sig` | u8[64] | |

Send it again until you get `RECOVERY_STATE`. The server answers at most twice a second.

### 0x48 RECOVERY_STATE (down)

u8 state. 1 = this is your recovery key here, 2 = you have another one here, 3 = your key has the account now, join again, 4 = the host has
to allow it, 5 = older than the last statement, or more than a day in the future.

### 0x49 DEVICE (up)

`device_body`, 96 bytes. See [Device key](#device-key).

| Field | Type | |
|---|---|---|
| `key` | u8[32] | The public one, for this server |
| `sig` | u8[64] | |

Send it again until you get `DEVICE_STATE`. The server answers at most twice a second.

### 0x4A DEVICE_STATE (down)

u8 state. 1 = you have no role here, 2 = your role counts, 3 = the host has to allow this PC first. Again when it changes.

### 0x50 CLIENT_UPDATE (down)

The host asks opentruck to look for an update. Empty, or a build id. The client only installs builds signed by us, never an
older one, and with automatic updates off it just tells the player. Another program can ignore it.

### 0x60 CHAT_SEND (up)

`chat_send_body`, 5 bytes, then the text

| Field | Type | |
|---|---|---|
| `cid` | u32 | Goes up with every line, never 0 |
| `len` | u8 | 1 to 200 |

Send it again until you get a `CHAT_ACK` with this `cid`. A line that starts with `/` is a command. You can send five lines at once,
then one every 1.5 seconds.

### 0x61 CHAT_MSG (down)

`chat_msg_body`, 18 bytes, then the name, the role and the text. The header says who wrote it.

| Field | Type | |
|---|---|---|
| `mid` | u32 | Every line comes twice, so skip a number you've had |
| `kind` | u8 | 0 = a player, 1 = the server to everyone, 2 = the server to you, 3 = private |
| `to` | u16 | Private: who it's for. You get your own back too |
| `role_rgb` | u32 | |
| `name_rgb` | u32 | 0xFFFFFFFF = normal |
| `name_len` | u8 | |
| `role_len` | u8 | |
| `text_len` | u8 | |

### 0x62 CHAT_ACK (down)

u32 `cid` of the line that arrived. You also get it for a line the server refused, and a chat line that says why.

### 0x63 COMMANDS (down)

The commands this player may use in the chat, so the game can fill them in while they type. It comes when they join and when it
changes, for example with their role. After that one page every 15 seconds. `commands_head`, 7 bytes, then `count` lines

| Field | Type | |
|---|---|---|
| `version` | u32 | Changes with the list |
| `page` | u8 | From 0 to `pages` - 1 |
| `pages` | u8 | 16 at most |
| `count` | u8 | Lines in this page |

Each line is a u8 length and its text, without the `/`. A list counts once you have all pages of its `version`. There are two kinds of lines:

- `group kick <player>`, a tab, then what it does. `<name>` has to be there, `[name]` doesn't, `on|off` is one of the two
- `<zone>`, then a tab and a name, as often as needed: what can go where a command says `<zone>`

### 0x70 GHOST (down)

`ghost_head`, 2 bytes, then `count` times u16 player id

| Field | Type | |
|---|---|---|
| `owned` | u8 | 0 = your choice, 1 = these are the ghosts |
| `count` | u8 | |

Ghosts and everybody else drive through each other. Every 5 seconds and on a change.

### 0x71 RAYCAST (down)

The server asks how high the ground is somewhere near you. `raycast_body`, 32 bytes

| Field | Type | |
|---|---|---|
| `req` | u32 | |
| `x` | f64 | |
| `top` | f64 | Start at this height and go straight down |
| `z` | f64 | |
| `len` | f32 | Metres, 2000 at most |

### 0x72 RAYCAST_HIT (up)

The answer. `raycast_hit_body`, 25 bytes

| Field | Type | |
|---|---|---|
| `req` | u32 | The one you got |
| `hit` | u8 | 0 = nothing there, 1 = hit |
| `y` | f64 | |
| `normal` | f32[3] | Which way the ground faces |

A program without the game can ignore `RAYCAST`. After 2 seconds the server gives up on you.

### 0x73 RAY_ASK (up)

The same `raycast_body`, when you want to know it somewhere your game hasn't loaded.

### 0x74 RAY_ANSWER (down)

`raycast_hit_body` with your `req`. `hit` 2 = nobody could tell.

### 0x75 MAP_STYLE (down)

u8 count, then that many `map_style_entry`: players whose dot on the map isn't the normal blue. Whoever isn't in it has a normal one.
Every 5 seconds and on a change, once the server has used it.

`map_style_entry`, 6 bytes

| Field | Type | |
|---|---|---|
| `player` | u16 | |
| `flags` | u8 | 1 = hidden, 2 = has a colour |
| `rgb` | u8[3] | |

### 0x76 MAP_SHARE (up)

u8, 1 = show me on the public map, 0 = don't. If you never send it you aren't shown. Send it with every answer to `TRAFFIC_OWNER`.

### 0x77 RULES (down)

u8 count, then that many `rule_entry`: game settings the server decides. The rest is up to the player. Every 5 seconds and on a
change.

`rule_entry`, 3 bytes

| Field | Type | |
|---|---|---|
| `id` | u8 | 1 = fatigue, 2 = fines, 3 = fuel (0 or 1 each), 4 = speed limiter in km/h, 0 = off, 5 = traffic amount, 0 to 10, 6 = speed limit where you are now, 20 to 200 km/h. The lowest limit counts. 7 = the game's own job offers, 0 = the lists only show this server's jobs |
| `value` | u16 | |

### 0x79 MAP_STYLE_MORE (down)

The same as `MAP_STYLE`, right after it when more than 194 players have a style: the rest of them. A `MAP_STYLE` with fewer than 194 means
there's no rest anymore.

### 0x78 ZONES (down)

The host's zones, to draw them on the map. `zones_head`, 7 bytes, then `count` zones. The list comes in pages, and a new one counts
once you have all pages of its `version`. You get all of them when you join and on a change, then one page every few seconds.

`zones_head`, 7 bytes

| Field | Type | |
|---|---|---|
| `version` | u32 | Changes with the list |
| `page` | u8 | From 0 to `pages` - 1 |
| `pages` | u8 | |
| `count` | u8 | Zones in this page |

Each zone is a u8 `size`, then `zone_entry`, its name, and `corners` times f32 x and f32 z. `size` counts everything after
itself. Use it to get to the next zone, later versions can put more at the end.

`zone_entry`, 16 bytes

| Field | Type | |
|---|---|---|
| `flags` | u8 | 1 = players in it drive through each other |
| `name_len` | u8 | Up to 24 |
| `corners` | u8 | 0 = a circle, or 3 to 24 |
| `limit_kmh` | u8 | Speed limit in it, 20 to 200 km/h, 0 = none. The lowest one counts, also against the limit in [RULES](#0x77-rules-down) |
| `x` | f32 | Middle of the circle, or of one around all corners |
| `z` | f32 | |
| `r` | f32 | Its radius in metres |

### 0x7A ZONE_LABEL (down)

The label of the zone you're in, to show it when driving in. `zone_label_head`, 3 bytes, then the text. In more than one zone with a
label it's the smallest one. It comes on a change and every 5 seconds, from the first time you were in such a zone. It covers
the host's zones and those of plugins.

`zone_label_head`, 3 bytes

| Field | Type | |
|---|---|---|
| `flags` | u8 | 1 = players in it drive through each other |
| `limit_kmh` | u8 | Its speed limit, 20 to 200 km/h, 0 = none |
| `len` | u8 | Bytes of text, 48 at most. 0 = you aren't in a zone with a label |

### 0x80 PLUGIN_MANIFEST (down)

The client plugins this server has. `manifest_head`, 5 bytes, then `count` times `manifest_entry` with its three texts

| Field | Type | |
|---|---|---|
| `serial` | u32 | |
| `count` | u8 | 8 at most, 0 = none |

`manifest_entry`, 41 bytes, then the id, name and version

| Field | Type | |
|---|---|---|
| `sha256` | u8[32] | Of the bundle |
| `size` | u32 | Bytes, 1 MB at most |
| `perms` | u16 | What it may use |
| `id_len` | u8 | |
| `name_len` | u8 | |
| `version_len` | u8 | |

`perms`: 1 = ui, 2 = nametags, 4 = telemetry, 8 = world, 16 = input, 32 = net, 64 = storage, 128 = camera, 256 = fatigue.

Ask the player before you run any of it, and remember the answer by the server's [key](#secure-login), not only its address. After the
secure login nobody on the way can change this list, and the `sha256` in it covers the bundles. With the old login somebody could. A bundle is `OTPB`, u8 1, u16 count, then per file u16 length and path, u32 size and the
file. They are Luau source, sorted by path.

### 0x81 PLUGIN_GET (up)

`plugin_get_body`, 37 bytes

| Field | Type | |
|---|---|---|
| `sha256` | u8[32] | Which bundle |
| `offset` | u32 | A multiple of 1024 |
| `count` | u8 | How many pieces, 16 at most |

### 0x82 PLUGIN_CHUNK (down)

`plugin_chunk_head`, 42 bytes, then the piece

| Field | Type | |
|---|---|---|
| `sha256` | u8[32] | |
| `offset` | u32 | |
| `total` | u32 | Size of the whole bundle |
| `len` | u16 | 1024, less for the last piece |

Nothing is sent again by itself. Ask again for what didn't arrive, and check the hash at the end.

### 0x83 PLUGIN_MSG (both)

A client plugin and its server plugin talking: u8 length and plugin id, u32 stream, u32 number, u16 length and a value of up to 1000
bytes.

`stream` is random each time your program starts. Numbers start at 1. Send a message again every 0.3 seconds until it's acked, for 5
seconds at most, and no more than 20 new ones a second.

A value starts with a u8: 0 = nil, 1 = false, 2 = true, 3 = f64, 4 = text (u16 length), 5 = array (u16 count, then the values), 6 = map
(u16 count, then u8 length, key and value each). At most 8 deep and 256 values.

### 0x84 PLUGIN_ACK (both)

u8 length and plugin id, u32 stream, u32 number of the message that arrived.

### 0x88 MENU_MSG (both)

Pages that server plugins put in the player's menu, and what the player does on them. Only with a server that has 64 in its features.
The body and the resending are those of `PLUGIN_MSG`, with its own streams and numbers, but the value is a piece of a message: u16 message
number, u16 piece number from 0, u8 1 for the last piece, then up to 900 bytes. Put together, the message starts with a u8:

- 1 = show a page (down): u32 epoch, u32 version, the page. It replaces the plugin's page that's there.
- 2 = take the plugin's page away (down): u32 epoch
- 3 = the plugin would like to open the menu on its page (down): u32 epoch
- 4 = the player did something (up): u32 version of the page, the event

Text here is a u16 length and UTF-8. `menu_page.h` has the limits and reads and writes all of it.

The page: title, u8 1 = forget what the player typed, u16 count, then each item: u8 type, u8 flags, u8 style, text id, text, then

| Type | | |
|---|---|---|
| 0 text, 1 button, 7 line | nothing more | |
| 2 text field | text value, text hint, u16 most bytes | |
| 3 number | f64 value, lowest, highest, step | |
| 4 choice | text value, text hint, u16 count, count x { text id, text } | |
| 5 switch | f64 0 or 1 | |
| 6 list | text hint for when it's empty, u16 count, count x { text id, text, text detail, text button, u8 1 = button off } | |

Flags: 1 = send a change right away, 2 = off, 4 = on the line of the one before, 8 = a list with a search field. Style: 0 plain, 1 title,
2 dim, 3 good, 4 bad, 5 warning, 6 accent.

The event: u8 0 = pressed, 1 = changed, text item id, text row id, u16 count, count x { text item id, text value, f64 value }: every field of
the page. The server checks it against the page it sent.

### 0x89 MENU_ACK (both)

Like `PLUGIN_ACK`, for a `MENU_MSG`.

### 0x8a MENU_HELLO (both)

Up: u32 session. Says that you show menu pages. Pick a random number, and a new one when you've lost the pages. Every second until the
answer, then every 10 seconds.

Down: u32 session, u32 epoch. Drop your pages when the epoch is a new one, here or in a `MENU_MSG`. The server sends them again.

## Limits

| Name in otp.h | Value |
|---|---|
| `MAX_PACKET` | 1200 |
| `MAX_NAME` | 32 |
| `MAX_SERVER_NAME` | 64 |
| `MAX_DESCRIPTION` | 120 |
| `MAX_ROLE` | 24 |
| `MAX_CHAT` | 200 |
| `MAX_SERVER_TEXT` | 200 |
| `MAX_PROPS` | 256 |
| `MAX_PROP_PATH` | 160 |
| `MAX_LAYOUT_NAME` | 32 |
| `MAX_STATE_HZ` | 60 |
| `TIMEOUT_MS` | 5000 |

The server drops what goes over these rates, per player. The first number is how many can come at once.

| What | At once | Per second |
|---|---|---|
| `STATE` | 180 | 90 |
| `ACCESSORIES` | 24 | 3 |
| `TRAFFIC_` messages, but not `TRAFFIC_OWNER` | 600 | 200 |
| Props | 60 | 20 |
| Plugins and rays | 300 | 100 |
| Everything else | 60 | 20 |

By default a server takes 8 players from one address.
