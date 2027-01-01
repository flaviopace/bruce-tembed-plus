#!/usr/bin/env python3
"""Connects the board to a Telegram bot, over USB. The key of the bot is stored only on the board.

1. On the phone write to @BotFather: /newbot, choose a name, copy the key it gives.
2. Run: python tools/telegram_setup.py <serial port>     (needs pyserial)

To remove it from the board: "settings telegramToken none" on the serial port.
"""
import getpass
import json
import re
import ssl
import sys
import time
import urllib.error
import urllib.request

import serial

try:  # Python on a Mac may not know any certificate authority
    import certifi

    trusted = ssl.create_default_context(cafile=certifi.where())
except ImportError:
    trusted = ssl.create_default_context()


def api(key, method):
    try:
        address = f"https://api.telegram.org/bot{key}/{method}"
        with urllib.request.urlopen(address, timeout=15, context=trusted) as answer:
            return json.load(answer)["result"]
    except urllib.error.HTTPError as error:  # the address holds the key: never print it
        sys.exit(f"Telegram refused the request ({error.code}): check the key.")
    except urllib.error.URLError as error:
        sys.exit(f"Telegram does not answer: {error.reason}")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    key = getpass.getpass("Bot key (not shown): ").strip()
    if not re.fullmatch(r"\d+:[\w-]{30,}", key):
        sys.exit("This does not look like a bot key.")
    bot = api(key, "getMe")["username"]
    input(f"On the phone open https://t.me/{bot} , press Start, write anything. Then press Enter here. ")
    chats = {}
    for update in api(key, "getUpdates"):
        chat = update.get("message", {}).get("chat", {})
        if chat.get("type") == "private":
            chats[chat["id"]] = chat.get("first_name", "?")
    if not chats:
        sys.exit("No message received by the bot: write to it and run this again.")
    for chat, name in chats.items():
        if input(f"Send the messages to {name}? [y/n] ").strip().lower() in ("y", "yes", "s", "si"):
            break
    else:
        sys.exit("Nothing changed.")

    board = serial.Serial()
    board.port, board.baudrate, board.timeout = sys.argv[1], 115200, 0.1
    board.dtr, board.rts = True, False  # do not reset the board
    board.open()

    def command(line, seconds=1.5):
        board.write((line + "\n").encode())
        end, data = time.time() + seconds, b""
        while time.time() < end:
            data += board.read(4096)
        return data.decode("utf-8", "replace")

    command(f"settings telegramToken {key}")
    command(f"settings telegramChat {chat}")
    command("settings telegram 1")
    saved = command("settings", 2.5)
    if f'"telegramChat": "{chat}"' not in saved or '"telegramToken": "***"' not in saved:
        sys.exit("The board did not save the settings: is it connected and on the main menu?")
    print("Done. Try it: on the board, RF > Config > Telegram test.")


main()
