# Farfara

A pocket-sized English coach for German speakers: 3,000 flashcards with spaced repetition, plus spoken conversations ("Plaudern"). This is the C++ firmware for the **Waveshare ESP32-S3-Touch-AMOLED-2.16** (SKU 33970). It runs on this board only. The interface is in German.

Flashcards work offline. Conversations are optional and need your own Cloudflare account and OpenAI API key.

## Install

You need [ESP-IDF 5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/get-started/). Connect the board by USB while holding **BOOT**.

Installing replaces the factory software, so make a backup first. Use at your own risk.

```sh
esptool.py --chip esp32s3 read_flash 0 0x1000000 factory-backup.bin
idf.py build
idf.py flash
```

Then unplug the board and plug it in again without holding BOOT. Flashcards work right away.

## Set up conversations

1. Create a device key with `openssl rand -hex 32` and keep it somewhere safe.
2. Publish the small server that connects the device to OpenAI:

   ```sh
   cd service
   npx wrangler deploy
   npx wrangler secret put DEVICE_TOKEN     # the device key
   npx wrangler secret put OPENAI_API_KEY   # your OpenAI key
   ```

3. Start the device normally, connect it by USB and run `python3 tools/setup.py` (macOS or Linux). It asks for your Wi-Fi, the address of the server and the device key, and stores them on the device.

OpenAI charges for conversations. Never put keys into the code.

## Make it yours

| What | Where |
| --- | --- |
| Words | `data/vocabulary.jsonl`, one card per line, in learning order. Keep the `id` of existing cards. |
| How the conversation partner behaves | The text at the top of `service/worker.mjs` |
| Screens and colors | `src/ui` |
| Learning schedule | `src/learning` |
| Pins and hardware | `main` |

To update a device over Wi-Fi, open **Einstellungen → Gerät und WLAN → WLAN-Update** on it and run `python3 tools/update.py <address>`. This works only from the computer that built the installed firmware, because its signing key stays there in `.farfara-local`.

The recordings for the speaker button are not included. Cards show "Kein Ton" (no sound) instead.

## License

[MIT-0](LICENSE): use, change and sell it as you like, no credit needed. The Montserrat font has its own [license](assets/fonts/OFL.txt).
