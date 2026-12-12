# Recover unreadable audio frames

The **Recover unreadable audio frames** action (`UnreadableAudioFrameRecoverer`) preserves readable Layer III audio while repairing identifiable damage. It preserves frame slots and sample timing, copies surviving compressed audio without re-encoding, and silences only units that cannot be recovered with their required coding parameters.

## When it applies

The action supports **MPEG-1, MPEG-2 and MPEG-2.5 Layer III CBR streams without CRC**, in mono, stereo, joint stereo and dual-channel modes. Supported sample rates are:

| Version | Sample rates (Hz) | Samples per frame |
|---|---|---:|
| MPEG-1 | 32000, 44100, 48000 | 1152 |
| MPEG-2 | 16000, 22050, 24000 | 576 |
| MPEG-2.5 | 8000, 11025, 12000 | 576 |

It no longer requires a DataBack marker. These cases are handled:

| Identified case | Action |
|---|---|
| Confirmed DataBack read-error sector | Mark its 512 bytes as erased; recover audio that does not depend on them. |
| Isolated syntactically invalid frame header | Reconstruct the required header fields from a unique CBR layout and intact neighboring headers. Preserve readable per-frame mode-extension and other nonconstant bits. |
| Invalid coding parameters | Discard the affected channel granule's parameters and retain its readable peers where their positions and dependencies remain known. Checks include `big_values > 288`, switched block type zero, a reserved Huffman table in a used region, and scalefactors exceeding a positive declared data length. |
| Reservoir reference before available data | Silence unavailable units and retain later units once their known lengths reach readable data. |
| Declared audio data extending beyond available reservoir data | Retain complete readable Huffman codewords before the boundary, when scalefactors and coding parameters survive. |
| Truncated final frame with a surviving header | Complete that frame's declared byte length; preserve its available audio and silence unavailable units. |

A DataBack sector is recognized only by the complete pattern: a 32-byte `***DataBack Read Error ` message containing spaces/digits and a final NUL, followed by 480 bytes of `0xEE`. A marker-looking string or a run of filler bytes alone is not proof of erased audio.

## Eligibility and unchanged files

1. Find a recognized Layer III stream to supply the MPEG version, bitrate, sample rate and channel mode.
2. Separate recognized leading/trailing metadata from the audio region. Tags are copied unchanged.
3. Try the possible CBR padding phases. All surviving valid headers must agree with the resulting frame positions and required stream fields.
4. Require at least ten intact matching headers and exactly one valid frame layout. Unmarked invalid headers require intact neighboring anchors; consecutive unmarked invalid headers and a final invalid header without a right anchor are rejected.
5. Analyze the coding parameters, reservoir references and known erasures. Write a temporary result only if its bytes differ from the input.

A clean eligible file returns `NOT_CHANGED`. So do unsupported layers, CRC-protected streams, VBR/spliced layouts that do not fit the CBR model, ambiguous boundaries, unrecognized extra data that prevents establishing a layout, and files without enough surviving headers. A different **valid** header is not automatically replaced: it may be legitimate VBR or a stream splice.

This action does **not** locate every possible damaged payload bit. Without an erasure marker or an identifiable structural inconsistency, altered Huffman bits can still form valid codes. Decoder success alone does not establish that the audio matches its undamaged source. Deleted bytes/whole missing frames with no reliable timing evidence and completely erased coding parameters cannot be reconstructed by guessing.

## How recovery works

MP3 frame boundaries do not necessarily delimit their own compressed audio. The `main_data_begin` pointer can refer to bytes stored in earlier frames (the bit reservoir). The action builds an immutable logical reservoir and a corresponding erasure map, then locates the audio owned by each channel granule.

- A complete readable channel granule retains its original coding parameters, scalefactors and Huffman bits.
- If only part of side information survives, a descriptor is used only when its required fields and all preceding lengths needed to locate its audio survive.
- If a granule starts with readable scalefactors and Huffman data but later reaches erased/unavailable bytes, decoding stops at a complete codeword, including escape and sign bits. The readable spectral prefix is retained; the remaining spectral coefficients are zero. The data length and `big_values` fields are adjusted.
- Silent units retain a known window-switch/block-type profile, or the compatible surviving joint-stereo peer profile when theirs is missing. This preserves synthesis behavior and avoids joint-stereo block-type errors in libmad/Qmmp.
- Readable chunks are repacked within their original known logical data interval. Audio owned by subsequent frames keeps its reservoir position; a readable following back-pointer also bounds how far a corrupt current data length may consume or overwrite. A silenced frame can therefore still carry readable compressed data needed by a later frame.
- MPEG-1 scalefactor sharing and MPEG-2/2.5 scalefactor partitions are respected, including long, short, mixed, start and stop blocks.
- Intensity stereo introduces channel dependencies. A reduced left component can survive when the right spectrum and its parameters remain complete. When a reduced/lost right component makes the intensity-band boundary unproven, the coupled components are silenced.
- MPEG-2.5 mixed-short codebook splits differ in deployed mpg123 and FFmpeg decoders. Prefix recovery stops before a disputed boundary if the codebooks differ, retaining only codewords decoded identically by both.

The main transformation does not invent replacement music, interpolate samples or re-encode surviving audio. Overlap in decoder synthesis filters can make the audible effect of a loss extend slightly outside its nominal granule.

## GUI and CLI

The action is offered in context menus for unknown, broken, fragmented or truncated audio diagnostics and the “too many streams” diagnostic. These warnings identify candidates; the checks above decide whether the action actually changes a file. It is also available in custom transformation lists. Scanning alone does not apply the action.

For CLI use, select a custom list containing the exact action name **Recover unreadable audio frames**, then run:

```sh
build/MP3Diags-unstable --session /path/to/session.ini --transf-list 1 /path/to/file.mp3
```

The existing session's transformation settings control temporary files, backups and processed destinations. The listening-test generator below creates an isolated session and preserves its clean/damaged inputs.

After an application the CLI logs three disjoint frame categories:

```text
recovered: N frames (X.XXX s); partly recovered: N frames (X.XXX s); silenced: N frames (X.XXX s)
```

Healthy, unaffected frame slots are excluded. “Recovered” means all required original channel data remains readable after repairing the affected slot. “Partly recovered” means some original channel data or spectral prefix survives. “Silenced” means the affected frame retains no recoverable audio. The duration is `frames × samples_per_frame / sample_rate`; a partly recovered frame's seconds describe its time span, not an equivalent amount of fully restored sound.

## Listening fixtures

Run the reproducible generator from the repository root:

```sh
bash tests/RecoveryListeningSamples.sh build
```

The default output is [`listening-tests/audio-frame-recovery`](../listening-tests/audio-frame-recovery/). The generator uses a clean 30-second excerpt, converts it to all nine supported sample rates in mono and stereo, damages copies sparsely, and invokes the real CLI transformation. A different source MP3 and output directory may be supplied:

```sh
bash tests/RecoveryListeningSamples.sh build /path/to/output /path/to/source.mp3
```

If the default fixture set already exists, choose a fresh output directory; the generator does not overwrite existing listening files.

Each format has **clean**, **damaged**, and **recovered** files, a comparison playlist, decoder logs, original hashes, damage-event timestamps and recovery counts. The damage combines a flipped synchronization bit, two DataBack sectors, an invalid `big_values` field and a truncated final frame. Most of each damaged file remains playable so the three versions can be compared manually in Qmmp.

Damage timestamps use the clean/recovered frame timeline; damaged playback may skip frames and therefore shift later playback positions.

Open `listen-all.m3u8` for all comparisons, or a format-specific playlist for one triplet. Encoding to a lower sample rate or mono changes the clean reference itself; compare each damaged/recovered file with its own clean encoding.

The fixture checks use FFmpeg and, when available, the installed libmad decoder used by Qmmp. Decoder tests demonstrate playability and sample counts; the user performs the listening comparison. The manifest distinguishes intentional fixture damage from any changes introduced by recovery.

## Regression checks

```sh
bash tests/GenericAudioRecovery.sh build
bash tests/UnreadableAudioFrameRecoverer.sh build
bash tests/MpegLsfRecovery.sh build
bash tests/RecoveryCliLog.sh build
```

These cover generic eligibility and rejection, byte preservation, reservoir dependencies, parameter validation, partial side information, Huffman boundaries, all supported MPEG versions, intensity stereo, metadata, idempotency and CLI frame/duration counts.

## Technical references

- [RFC 5219: MP3 framing, reservoir and application data units](https://www.rfc-editor.org/rfc/rfc5219.html).
- [mpg123 Layer III decoder: side information, scalefactors and Huffman decoding](https://github.com/libsdl-org/mpg123/blob/master/src/libmpg123/layer3.c).
- [FFmpeg MPEG audio decoder](https://github.com/FFmpeg/FFmpeg/blob/master/libavcodec/mpegaudiodec_template.c).
