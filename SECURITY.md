# Security

This page tells what the encryption of NowTree protects, what it does not protect,
and how to report a problem. Nobody outside the project has checked the code yet.
Real boards ran it only in [short tests](docs/BOARD_TESTS.md), and nobody attacked them in these tests.

## Report a problem

Please do not open a public issue for a security problem.

Open the **Security** tab of this repository and choose **Report a vulnerability**. Only the
maintainers can read your report. Please write:

- the version of the library, and the boards,
- what an attacker can do, and what they need for it,
- the steps to show it. Remove your real passwords and keys first.

Fixes go into the newest version. Older versions get no fixes.

## What is protected

Every message is encrypted and signed with AES-128-CCM. The key comes from the network
name and password. Somebody near your boards who does not know the password:

| Cannot | Because |
|---|---|
| Read a status or a command | The content is encrypted |
| Send a fake status or command | Every message has a signature of 8 bytes |
| Change a message | The signature covers all bytes, except the number of hops that are left |
| Repeat a recorded message, with the exceptions below | Every message has a number, and a board drops old numbers |
| Move your network to another channel | This message is signed too |

The library does not send passwords or keys to the logger.

## What is not protected

**All boards share one key.** Somebody who has one board can read the key from its flash
memory. With it they can read every message, act as every board, and send commands.
Taking a board away from the network does not help. You must change the password on all other
boards.

**The flash memory is not encrypted by the library.** It holds the network key. If somebody
can take a board, turn on flash encryption and NVS encryption of the ESP32. They are not
part of this library, and were not tested with it. If your own program saves passwords, the
same is true for them.

**Some facts are readable.** Everybody in range can see the addresses of the boards, the
type, size and time of each message, the target of a command, its groups, and which
boards run on battery.

**A recorded message can work again in these cases:**

- A board forgets the message numbers when it restarts. After that, an old message of
  another board can be accepted one time, until the board hears a newer one. For example, the
  root can get an old status. A node does not run an old command, because it first
  waits for an answer of the root to a random number.
- The same happens at the root after `forgetNode()`.
- Somebody can stop a message on its way and deliver it later, if no newer message of the
  same sender arrived.

So do not use a command alone for something dangerous, like opening a door or starting a machine.
Let your program check it in another way too. For example, put the time or a number in your command.

**The radio can be disturbed.** Somebody near your boards can jam the channel, or send many
messages. Then the network stops until they end.

**Recorded messages can be read later.** If somebody learns the password one day, they can
also read what they recorded before.

**After the root, you are on your own.** The library does not protect what your program sends to
the internet. Use an encrypted connection, for example MQTT with TLS. The example
RootMqtt does not use one by default.

## What you should do

1. **Use a long random password.** An attacker who recorded one message can try passwords on
   their own computer, as fast as they can. 12 characters is the least that the library
   accepts. 20 random characters are better.
2. **Do not use the password of your Wi-Fi.** Every node holds the network password. Only the
   root needs the Wi-Fi password.
3. **Give each network its own password**, also at another place.
4. **Do not put passwords in a public repository.** The examples read them from `secrets.h`,
   which Git ignores.
5. **Change the password when a board is lost or sold.** Erase its flash memory before you give
   it away.

## When the flash memory of a node was erased

The node starts with a new random message number. If it is lower than the old one, the other
boards drop its messages, but a neighbor tells the node its last number. Then the node goes above it and
joins again, without your help. Recorded answers do not work, because each answer names
a new message of the node.

A node that was only off still has its number, also after a long time.

If you do not know why the memory was erased, change the password.

The details are in [PROTOCOL.md](docs/PROTOCOL.md).
