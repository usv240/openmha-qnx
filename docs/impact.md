# What a software crash costs a passenger who needs the car's speakers

A passenger with hearing loss hears the conversation through processing on the car's computer, and the
seat-belt chime through the same speakers. When that software fails, they can lose both.

**The conversation.** On this QNX 8.0 chain before the guard, killing openMHA mid-sentence left
2.1 to 2.5 s of silence each time (5 of 5 kills, openMHA restarted by QNX's launcher;
[results/recovery-time-before-guard.txt](results/recovery-time-before-guard.txt)): five or six words of
the conversation at the pace of our test speech (81 words in 31.7 s, [`host/make-speech.ps1`](../host/make-speech.ps1)).
With the guard, the same kill, 8 times, went unheard 7 times, and the eighth was back in 0.11 s
([results/recovery-time-qnx.txt](results/recovery-time-qnx.txt)).

**The warnings.** Below: 11 recalls in which a car's own audio software lost a required warning, and
each of those failures tried against this chain's chime.

## When car audio software fails, the required sounds go with it

A car's audio software carries sounds the law requires: the seat-belt warning (FMVSS 208 in the US) and,
on electric and hybrid cars, the pedestrian warning sound (FMVSS 141; UN Regulation 138 in Europe). Those
sounds have failed, again and again, in the audio software around them. These are NHTSA's own records,
fetched from its recall API by [`tools/recalls.py`](../tools/recalls.py) into
[`results/nhtsa-recalls.txt`](results/nhtsa-recalls.txt):

| recall | vehicles | what NHTSA says failed | the remedy |
|---|---|---|---|
| [14V-301](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=14V301) GM, 2014 | 57,512 | the radio may become inoperative, and with it the seat-belt and door chimes | update the radio software |
| [22V-045](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=22V045) Tesla, 2022 | 817,143 | the seat-belt chime may not sound when the car starts | over-the-air software update |
| [22V-063](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=22V063) Tesla, 2022 | 578,607 | sounds played through the external speaker while driving (Boombox) may obscure the pedestrian warning | software update that disables it while driving |
| [22V-953](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=22V953) Lincoln, 2022 | 101,001 | the seat-belt chime may sound for too short a time | update the audio control module software |
| [23V-031](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=23V031) Land Rover, 2023 | 868 | the pedestrian warning is not loud enough when stationary and in reverse | update the audio amplifier software |
| [24V-153](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=24V153) Tesla, 2024 | 6,557 | a factory reset muted the pedestrian warning | over-the-air software update |
| [24V-925](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=24V925) GM, 2024 | 7,606 | the pedestrian alert may have incorrect software and be too quiet | update the body control module software |
| [25V-389](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=25V389) Dodge, 2025 | 8,390 | the amplifier may be missing software, so no exterior sound, pedestrian warning included | inspect and update the amplifier software |
| [25V-489](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=25V489) Ford, 2025 | 56,473 | the seat-belt chime may not sound | update the audio control module software |
| [25V-878](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=25V878) GM, 2025 | 81,177 | the pedestrian alert does not change its volume enough between stopped and slow | update the body control module software |
| [26V-415](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=26V415) Ford, 2026 (expands [25V-691](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=25V691), 43,438) | 66,383 | a software error may stop the pedestrian warning sound at certain speeds | update the audio control module and DSP software |

The vehicles listed in these 11 recalls add up to 1.78 million (25V-691 counted once, in its expanded
form; a car in two recalls counts twice). Each one is a required sound that the car's own software
silenced, shortened, buried or turned down.

None of these recalls involved a hearing-loss component or a supplier's processing: in each, the car
maker's own audio software lost the sound. They show how required sounds fail in software. The next
section is why the same sounds are about to share that software with other companies' code.

## The same path is opening to third-party code

[QNX Sound](https://qnx.software/en/software/products-and-solutions/qnx-sound) moves the car's audio from
dedicated DSP chips to software on the central computer, and its launch said it "allows 3rd party
signal processing suppliers to compile and deploy their own c-code algorithms"
([BlackBerry, 2024](https://www.prnewswire.com/news-releases/blackberry-launches-qnx-sound-the-complete-audio-and-acoustics-innovation-platform-for-software-defined-vehicles-302028287.html)).
Safety alerts are on the same list of what QNX Sound manages. So the warning sounds above will share a
computer, and an audio path, with processing written by other companies, of which a hearing-loss
component is one kind.

That is the question this project measures an answer to: **when the third-party processing fails, what
keeps the required sounds?** Here, the answer is a small process that owns the speaker
(`hearing-guard`): it plays the processing's output when it comes in time and the microphone when it
does not, limits every sample, and plays the warning itself, mixed in after it has chosen what to play.
openMHA is the third-party processing; the warning is a cabin chime.

The guard is not about openMHA. Any supplier's code connects through one header
([`guard/guard_client.h`](../guard/guard_client.h): connect once, then one call per 16 ms block) and gets
the same: its late, hung, dead or unplayable blocks are replaced, the chime and the ceiling are applied
after it. To check that, [`target/any-processor.sh`](../target/any-processor.sh) takes both openMHAs away
and runs two copies of [`speech-lift`](../guard/speech-lift.c), a consonant-range lift that shares no code
with openMHA, in their place, then kills each in turn. Over 5 runs the standby copy took over with no
block of fallback, the microphone followed with no silent block, and SLM brought openMHA back without the
guard restarting ([results](results/any-processor-qnx.txt)). One guard can stand in front of whichever
processing a car maker buys.

## Each failure in those recalls, tried on this chain

[`target/recall-modes.sh`](../target/recall-modes.sh) on QNX 8.0 in QEMU, on the image this repository
builds, with a test tone at -6 dB in place of the microphone so that the rest of the sound is loud. The
chime peaks at -20 dB re full scale. Two measurements of each: the guard's own count of what it played,
and [`tools/chime_check.py`](../tools/chime_check.py), which rebuilds the chime sample for sample, finds
it in the guard's record of every block it played, and measures the rest of the sound under its notes
without the guard's counters. "Clearance" is how far the rest of the sound was under the chime's notes,
in the worst block. Output: [`results/recall-modes-qnx.txt`](results/recall-modes-qnx.txt).

| failure in the recalls | tried here | the chime, as played |
|---|---|---|
| another sound plays over the warning (22V-063) | the listener's volume and every compression gain at the top of what the rules allow, under a loud input | whole; clearance 10.0 dB (guard and audio agree) |
| the software making the sound stops (14V-301, 22V-045, 25V-489, 26V-415) | both openMHAs killed (`kill -9`) just before the alert | whole, all 63 blocks over the guard's fallback; clearance 9.9 dB |
| it hangs | the played openMHA stopped (`SIGSTOP`) | whole; clearance 10.0 dB |
| a setting turns it down (24V-153; too quiet: 23V-031, 24V-925, 25V-878) | a request for -100 dB volume (refused), then the lowest the rules allow, -40 dB | at its own -20 dB peak; the listener's volume does not reach it; clearance 32.4 dB |
| the component that plays it is gone (25V-389) | the guard itself killed, then the alert sent | delivered to the restarted guard after 225 ms and played whole: late, not lost; clearance 10.0 dB |
| the sound path stalls | two tasks above the guard's priority for 0.4 s during the alert | paused 0.31 s, then the rest of it, nothing lost; in an earlier run the device rejected a block and the guard played that part again |

In every case the rest of the sound was at least 9.9 dB under the chime, and the chime came out at its
own level: fitted from the audio, -20.0 dB in all five chimes the record holds (the restart in the
fifth row starts a new record). The alert reached the guard in 3-23 ms, and 225 ms when the guard
itself had to restart first.

What this does not show: the chime here is a cabin chime in one output; a pedestrian warning plays
outside the car through its own speaker, which this demo does not have. Nothing here is certified,
assessed or compliant with FMVSS 141, FMVSS 208 or UN R138, and nothing here would have prevented a
particular recall: these are the failure modes the recalls describe, tried against one design.

## What trying them found in our own guard

Two flaws, both fixed in the guard and both visible in the results file:

- **The chime could be buried.** The guard ducked the rest of the sound by a fixed 12 dB. On this chain
  that happened to be enough, but only just: with the rest as loud as the rules allow, the fixed duck
  would have left the rest 3.5 dB under the chime, and right after a guard restart, when the fallback is
  louder, 0.4 dB under it. Nothing held it there: openMHA may hand the guard any block up to full scale,
  and on the host a 300 Hz sine at 0.9 would have been 7.1 dB over the chime. The guard now ducks each
  block as far as it must, down to -40 dB, for the rest to be at least 10 dB under the notes, and
  measures that on every block it plays ([`guard_dsp.h`](../guard/guard_dsp.h),
  [host test](results/guard-tests-host.txt)).
- **An underrun cut a piece out of it.** In one hang round the device rejected a block that had the
  chime in it, and those 16 ms of the chime were never played; the audio check showed the rest no
  longer lining up with it (fitted -26.8 dB). The guard's own counters said 63 blocks and 10.0 dB,
  because they counted blocks mixed, not played. Now the guard keeps the chime as it was before each
  block, puts it back when the device rejects the block, and counts only blocks the device took
  (`alert_blocks_replayed` in its status).

## Who else it serves

About 36 million licensed US drivers are 70 or older
([IIHS, 2024](https://www.iihs.org/research-areas/older-drivers)), and nearly two-thirds of US adults over
70 have hearing loss ([Goman & Lin, AJPH 2016](https://doi.org/10.2105/AJPH.2016.303299)). In-car
processing for one listener's hearing is being built (Cerence's
[US12063476B2](https://patents.google.com/patent/US12063476B2/en), Harman's
[Personi-Fi](https://news.harman.com/releases/media_kit_release-20190416)), and that processing is
exactly the kind of third-party component above. For hearing research, a processing crash ends a
listening session; an openMHA user once reported live processing breaking off with ALSA read and write
errors ([openMHA #29](https://github.com/HoerTech-gGmbH/openMHA/issues/29), 2019). The port's ALSA
changes recover from such errors instead of stopping, and are offered upstream with the rest
([porting.md](porting.md)).
