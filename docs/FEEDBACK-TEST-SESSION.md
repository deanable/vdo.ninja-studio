# Feedback Guard Test Session

Use this guide to test the Return Feed feedback guard with friends.

## What the guard does

While Return Feed is on, the plugin watches the OBS program audio. If it hears a tone that grows and stays on one pitch, it turns Return Feed off and shows a banner: "Feedback detected (<Hz>): Return Feed turned off".

## Settings (Windows registry)

The plugin stores settings in `HKEY_CURRENT_USER\Software\VDO.Ninja\Studio`.

| Value | Type | Default | Meaning |
|-------|------|---------|---------|
| `feedbackGuardEnabled` | DWORD | 1 (on) | 0 turns the guard off |
| `feedbackGuardDebug` | DWORD | 0 (off) | 1 logs candidate tones |

Set a value with PowerShell (run as your user):

    reg add "HKCU\Software\VDO.Ninja\Studio" /v feedbackGuardDebug /t REG_DWORD /d 1 /f

Restart OBS after you change a value.

## Where to see the log

OBS log: `%APPDATA%\obs-studio\logs\` (the newest file). Search for `FeedbackDetector`.

Debug lines look like:

    [FeedbackDetector] candidate 1200 Hz frames=5 peak=-30.1 dB rise=8.2 dB tonality=12.4

A trigger line looks like:

    [FeedbackDetector] TRIGGER: feedback at 1200 Hz, peak=-30.1 dB, rise=8.2 dB -> Return Feed turned off

## Test steps

1. Turn on `feedbackGuardDebug`. Restart OBS.
2. Start the room. Turn on Return Feed. Use speakers, not headphones.
3. Hold a guest's microphone near the speaker. Note the time.
4. Check that the banner appears and Return Feed turns off.
5. Check the log for the candidate lines before the trigger.
6. Test with speech and with music. Note any false trigger.
7. Send the log file and the notes to the developer.

## What to report

- Did Return Feed turn off on real feedback? Yes or no.
- Did it turn off on speech or music? Yes or no. What was playing?
- Time of each event.
- The OBS log file.
