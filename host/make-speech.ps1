# make-speech.ps1 - the speech that target/listen-demo.sh plays into the chain in place of the microphone.
# Windows text-to-speech (System.Speech, part of .NET Framework) at 48 kHz mono, then host/speech-raw.py adds
# quiet room noise and writes the raw stereo file the guard's -t file: input reads.
#
#   powershell -ExecutionPolicy Bypass -File host/make-speech.ps1 [out.wav]
#   python host/speech-raw.py out.wav speech.raw
#   scp -P 2222 speech.raw root@localhost:/data/speech.raw
#
# SPDX-License-Identifier: AGPL-3.0-or-later
param([string]$Out = "speech-tts.wav")
Add-Type -AssemblyName System.Speech
$s = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(48000,
    [System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, [System.Speech.AudioFormat.AudioChannel]::Mono)
$s.Rate = 0
$s.SetOutputToWaveFile((Join-Path (Get-Location) $Out), $fmt)
$s.Speak("This is a hearing aid chain running on QNX. Two copies of the processing run side by side, " +
    "and a small guard process plays one of them. Listen for the moment one copy is killed. Nothing changes: " +
    "the other copy was already processing the same sound. When both copies are killed, the guard plays the " +
    "microphone itself, limited and compressed, until the processing is back. Only a crash of the guard itself " +
    "is silence, and it lasts about half a second.")
$s.Dispose()
Write-Output "$Out written"
