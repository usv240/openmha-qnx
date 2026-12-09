# make-voices.ps1 - speech for training the scene classifier (scene/train.py): Windows text-to-speech, every
# installed voice at three speaking rates, 48 kHz mono, one WAV per voice and rate. train.py holds one voice
# out entirely to test on, so the accuracy it reports is for a voice the model never heard.
#
#   powershell -ExecutionPolicy Bypass -File scene/make-voices.ps1 OUTDIR
#
# SPDX-License-Identifier: AGPL-3.0-or-later
param([string]$Dir = "voices")
Add-Type -AssemblyName System.Speech
New-Item -ItemType Directory -Force $Dir | Out-Null
$lines = @(
    "Could you pass me the menu, please? I think I will have the soup today.",
    "The train to the city leaves from platform four in ten minutes.",
    "We moved the meeting to Thursday afternoon, just after lunch.",
    "My sister lives near the river, in a small house with a red door.",
    "Turn left at the second light, and the pharmacy is on your right.",
    "I have not seen the film yet, but everyone says it is very good.",
    "The weather should clear up by the weekend, so we can go walking.",
    "Please remember to bring your library card on Monday.",
    "He told me the story twice, and it was funnier the second time.",
    "The bakery opens at seven, and the bread is still warm at eight.",
    "Can you hear me at the back of the room? Let me speak a little louder.",
    "Our flight was delayed, so we waited at the gate for two hours.",
    "She plays the piano every evening after dinner.",
    "The doctor will see you now. Please come this way.",
    "I would like a window seat, if there is one left.",
    "The children built a tall tower out of wooden blocks.",
    "Do you know if the post office is still open at this hour?",
    "We should leave early tomorrow, before the traffic gets bad.",
    "That is the third time this week the printer has jammed.",
    "Grandmother makes the best apple pie I have ever tasted."
)
$s = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(48000,
    [System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, [System.Speech.AudioFormat.AudioChannel]::Mono)
$i = 0
foreach ($v in $s.GetInstalledVoices()) {
    $name = $v.VoiceInfo.Name
    $s.SelectVoice($name)
    foreach ($r in -2, 0, 2) {
        $s.Rate = $r
        $tag = ($name -replace "Microsoft ", "" -replace " Desktop", "").ToLower()
        $s.SetOutputToWaveFile((Join-Path (Resolve-Path $Dir) "$tag-rate$r.wav"), $fmt)
        $s.Speak(($lines | Get-Random -Count 12 -SetSeed (100 + $i)) -join " ")
        $i++
    }
}
$s.SetOutputToNull()
$s.Dispose()
Get-ChildItem $Dir | ForEach-Object { "{0} {1:N1} s" -f $_.Name, (($_.Length - 44) / 96000) }
