## Solar Winds patcher for AWE64 Gold

On AWE64 Gold hardware, the digital effects in Solar Winds are often distorted/overly loud and the game can hang during combat once effects play. This patcher fixes both problems by doing the following:

1. Creates bakup copies of both files it's about to modify.

2. Patches SOLAR1.EXE:
  - fn6 table entry 0x6B06 → 0x083A
  - NOPs the init's "already initialized" jump

3. Rebuilds the user's BH_VFD.DAT:
  - decodes the Creative 4-bit and 2.6-bit ADPCM effects to 8-bit PCM
  - resamples them to 4000 Hz
  - applies 2x gain to match the ADPCM version
  - rebuilds the bank to exactly the original file size

The patcher can be built either for modern 32/64-bit x86 using GCC or as a 16-bit DOS executable using a recent version of Open Watcom.

32-bit build: `gcc -O2 -o SOLARFIX.EXE solarfix.c`
16-bit build: `wcl -bcl=dos -fe=SOLARFIX.EXE solarfix.c`

To use, copy SOLARFIX.EXE into the game's directory and run it once. After that the game should work normally with sound effects enabled on a system with an AWE64 Gold.

The modern and 16-bit DOS patcher versions have been tested against both the v1.0 and v1.1 shareware releases of Solar Winds on a 486 with a Creative AWE64 ISA (CT4500).

The patcher contains no original game data.

====

## How it Works

#### Update "function 6"

Early versions of Creative's CT-VOICE.SB driver contain what appears to be a placeholder value for one of the function table entries (function 6, PlayVoiceSample). As-is, it points outside of the driver's image.

Solar Winds embeds one of these versions of Creative's driver right into SOLAR1.EXE and never updates the placeholder to the real play routine. So, when the game calls PlayVoiceSample, it jumps to some arbitrary location outside the driver in the game's memory/resource block.

We change two bytes in that function table: 0x06 0x6B -> 0x3A 0x08.

This points the function table at the real play routine inside the embedded CT-VOICE driver. Now when the game tries to play a sound effect, it calls the correct driver code.

#### Force initialization

During initialization the driver's init routine checks whether that same function pointer is already pointing at 083A to determine whether the sound card has already been initialized. If so, it doesn't initialize the sound card a second time. But, because that function pointer was never being set correctly, this was technically dead code and the sound card initialization was always performed.

But now that this patcher *does* set the correct function pointer, this check would always pass and skip the sound card initialization.

We change the two bytes containing the "if" instruction: 0x74 0x25 -> 0x90 0x90

This turns the "is sound already initialized?" check into two NOP instructions, which makes the game always perform the sound card initialization. This is only ever called once at startup, so the behavior ("always initialize the sound card once") is still exactly the same as before.

These first two changes combined fix the distorted/loud/garbled SFX output, leaving just the intermittent hang.

#### Convert the ADPCM sound bank to PCM

The digital effects are stored in BH_VFD.DAT as Creative VOC type-1 blocks. Sample 1 (the player's shooting sound) is already 8-bit PCM, but samples 2–6 use Creative ADPCM compression. The AWE64's DSP is capable of decoding both formats, which suggests the ADPCM/abort bookkeeping in the older driver embedded in Solar Winds is what eventually leaves the DSP busy and causes the hang.

Converting the bank to plain PCM avoids getting the DSP into the bad state and eliminates the hang.

During ADPCM decode, the samples end up at about half scale, so the patcher applies 2x gain so the converted effects keep roughly the loudness as before.

The decoded effects are resampled to 4000 Hz. That is a deliberate size tradeoff: the game’s loader advances its next-resource pointer by ((bytes_read >> 4) + 1) paragraphs, so keeping BH_VFD.DAT at exactly its original size keeps the following resources where the game expects them. To squeeze the last bits into that size, the patcher trims the last effect (player death/explosion) by ~4ms.

Without keeping BH_VFD.DAT at its original size, the sound is still fixed but overflows the resource block and produces "Memory allocation error. Cannot load COMMAND, system halted" when you exit the game. The compressed samples are generally short/noisy sound effects, so the impact from the resample is minimal.
