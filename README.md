# yeetuz-x-flipper-pack

Egne Flipper Zero-apper og animasjonspakker, bygget med [ufbt](https://github.com/flipperdevices/flipperzero-ufbt).

Bare for autorisert bruk: test på enheter og nettverk du eier eller har skriftlig tillatelse til å teste.

## Apper (`apps/`)

| app | hva den gjør | aktiv sending? |
|---|---|---|
| `logbook` | Tidsstemplede notater til SD-kortet, med visning av logg og øktmarkører | nei |
| `uart-term` | Seriell terminal på pinne 13/14 med baud-konfig, scrollback og Ctrl-C | sender tekst du skriver |
| `rfscout` | Passiv Sub-GHz RSSI-skanner, uten ekstra maskinvare | nei (RX) |
| `waterfall` | Passiv Sub-GHz båndwaterfall | nei (RX) |
| `subdecode` | Passiv OOK-protokolldekoder (Princeton/CAME/NICE/Keeloq) | nei (RX) |
| `nfc-profiler` | Passiv NFC-kortprofiler: UID, ATQA og SAK, rapport til SD | nei (leser) |

Bygg en app:

```sh
cd apps/logbook
ufbt build        # gir dist/yeetuz_logbook.fap
ufbt launch       # kopierer til enheten og starter den
```

## Animasjonspakker (`asset-packs/`)

- `yeetuz-ops-pack`: seks operatør-animasjoner (boot, matrix, radar, wifi, crack, skull)
- `noface`: animert balaklava-motiv
- `polsa-pack`: animert pølsehund
- `haha-pack`: «ha ha»-animasjon

Hver pakke har sine egne `gen_pack.py`/`build.py` og push-skript. Forhåndsvisninger ligger i `preview/`.

## Lisens

MIT. Se `LICENSE`.
