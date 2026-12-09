# Boots the QNX 8.0 x86_64 image in QEMU on Windows (headless).
#   Serial console -> console.log ; SSH -> localhost:2222 (root, key ~/.ssh/qnx_vm)
#   Stop with: Stop-Process -Id (Get-Content qemu.pid)
# WHPX can't run QNX 8.0 on this laptop (LAPIC timer / "Unexpected VP exit code 4"), so TCG emulation is used.
# tb-size caps TCG's translation cache (default 1 GB); Windows on this laptop is short of commit memory.
# Audio card (-Card):
#   virtio (default) - virtio-sound-pci, driven by sndrv-ctrl-virtio_snd.so from Midknight56/qnx-virtio-snd
#                  (Apache-2.0). Playback and capture both work.
#   usb - QEMU usb-audio on UHCI (or xHCI). QNX io-usb-otg does not finish enumerating it (8 Dec 2026).
#   hda           - ICH9 HDA (8086:293e). QNX's HDA mixer rejects QEMU's codec (0x1af40022), so this does not
#                   reach /dev/snd; kept for the record. See work/qnx-hda-fix.
# Audio backend (-Audio, default none = no sound card): wav records the guest's playback to guest-out.wav (no capture);
#   silent paces playback and capture in real time with no sound (capture reads silence); dsound uses the Windows
#   speakers and microphone.
# -AudioOpts adds audiodev properties, e.g. "timer-period=5000,out.buffer-length=60000" (microseconds).
param([string]$Accel = "tcg,thread=multi,tb-size=256", [ValidateSet("wav","dsound","silent","none")][string]$Audio = "none",
      [ValidateSet("virtio","usb","hda")][string]$Card = "virtio", [string]$AudioOpts = "")
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $here
$qemu = "C:\Program Files\qemu\qemu-system-x86_64.exe"
$qargs = @(
  "-accel", $Accel,
  "-machine", "pc", "-cpu", "max", "-smp", "2", "-m", "512M",
  "-kernel", "ifs.bin",
  "-drive", "file=disk-qemu,format=raw,if=ide,id=drv0",
  "-netdev", "user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22,hostfwd=tcp:127.0.0.1:33337-:33337",
  "-device", "virtio-net-pci,netdev=net0",
  "-device", "virtio-rng-pci",
  "-display", "none", "-serial", "file:console.log", "-monitor", "none"
)
if ($Audio -ne "none") {
  if ($Audio -eq "wav") { $qargs += @("-audiodev", "wav,id=snd0,path=guest-out.wav") }
  elseif ($Audio -eq "silent") { $qargs += @("-audiodev", "none,id=snd0") }
  else                  { $qargs += @("-audiodev", "dsound,id=snd0") }
  if ($AudioOpts) { $qargs[-1] += ",$AudioOpts" }
  if ($Card -eq "virtio") { $qargs += @("-device", "virtio-sound-pci,audiodev=snd0") }
  elseif ($Card -eq "usb") { $qargs += @("-device", "piix3-usb-uhci,id=uhci", "-device", "usb-audio,audiodev=snd0,bus=uhci.0") }
  else                 { $qargs += @("-device", "ich9-intel-hda,msi=off", "-device", "hda-duplex,audiodev=snd0") }
}
$p = Start-Process -FilePath $qemu -ArgumentList $qargs -PassThru -WindowStyle Hidden -RedirectStandardError qemu-stderr.log
$p.Id | Set-Content qemu.pid
"QEMU started, pid $($p.Id)"
