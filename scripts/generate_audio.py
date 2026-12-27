import asyncio
import os
import edge_tts

WORDS_FILE = os.path.join("..", "data", "words.txt")
OUTPUT_BASE = os.path.join("..", "sd_card", "audio")
DIR_MALE = os.path.join(OUTPUT_BASE, "m")
DIR_FEMALE = os.path.join(OUTPUT_BASE, "f")

VOICE_MALE = "de-DE-ConradNeural"
VOICE_FEMALE = "de-DE-KatjaNeural"

# Parallelität begrenzen, um Rate-Limits zu vermeiden
SEMAPHORE = asyncio.Semaphore(5)

async def synthesize(text: str, voice: str, out_path: str):
    if os.path.exists(out_path) and os.path.getsize(out_path) > 0:
        return
    async with SEMAPHORE:
        try:
            communicate = edge_tts.Communicate(text, voice)
            await communicate.save(out_path)
            print(f"[OK] {out_path} -> '{text}'")
        except Exception as e:
            print(f"[FEHLER] {out_path} ('{text}'): {e}")

async def main():
    os.makedirs(DIR_MALE, exist_ok=True)
    os.makedirs(DIR_FEMALE, exist_ok=True)

    if not os.path.exists(WORDS_FILE):
        print(f"Fehler: {WORDS_FILE} nicht gefunden!")
        return

    with open(WORDS_FILE, "r", encoding="utf-8") as f:
        words = [line.strip() for line in f if line.strip()]

    print(f"Starte Generierung für {len(words)} Wörter...")
    tasks = []

    # System-Ansage generieren
    ready_path = os.path.join(OUTPUT_BASE, "bereit.mp3")
    tasks.append(synthesize("System bereit.", VOICE_FEMALE, ready_path))

    # Wortliste generieren (00000.mp3, 00001.mp3, ...)
    for idx, word in enumerate(words):
        filename = f"{idx:05d}.mp3"
        tasks.append(synthesize(word, VOICE_MALE, os.path.join(DIR_MALE, filename)))
        tasks.append(synthesize(word, VOICE_FEMALE, os.path.join(DIR_FEMALE, filename)))

    await asyncio.gather(*tasks)
    print("\nFertig! Kopiere den Ordner 'sd_card/audio' direkt auf deine MicroSD-Karte.")

if __name__ == "__main__":
    asyncio.run(main())
