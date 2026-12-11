# Boots the QNX 8.0 image in QEMU on Windows (headless): x86_64 (QEMU pc, the default) or, with -Arch aarch64le,
#   QEMU virt with a Cortex-A76 (the Raspberry Pi 5's core; build with ARCH=aarch64le). Needs QEMU 8.2 or later (virtio-sound-pci).
#   .\host\run-qemu.ps1 -Image <dir with ifs.bin and disk-qemu> -Audio dsound
#   The build writes the image to $WORK/image/output in WSL, e.g. \\wsl$\Ubuntu-22.04\home\<you>\openmha-qnx-work\image\output
#   (QEMU writes to disk-qemu, so -Image copies both files into host\image\ first unless -InPlace is given).
#   Serial console -> host\console.log ; SSH -> localhost:2222 as root with the key whose .pub was given to
#   scripts/build-all.sh (e.g. ssh -i ~/.ssh/qnx_vm -p 2222 root@127.0.0.1)
#   Stop with: Stop-Process -Id (Get-Content host\qemu.pid)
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
      [ValidateSet("virtio","usb","hda")][string]$Card = "virtio", [string]$AudioOpts = "",
      [string]$Image = "", [switch]$InPlace, [ValidateSet("x86_64","aarch64le")][string]$Arch = "x86_64", [string]$Qemu = "")
if (-not $Qemu) { $Qemu = if ($Arch -eq "aarch64le") { "C:\Program Files\qemu\qemu-system-aarch64.exe" } else { "C:\Program Files\qemu\qemu-system-x86_64.exe" } }
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
# Work in host\ (console.log, qemu.pid, qemu-stderr.log go there) and give the caller its directory back.
Push-Location $here
try {
$dir = $here
if ($Image) {
  # ProviderPath: for \\wsl$\... .Path is "Microsoft.PowerShell.Core\FileSystem::\\wsl$\...", which QEMU cannot open
  if ($InPlace) { $dir = (Resolve-Path $Image).ProviderPath }
  else {
    $dir = Join-Path $here "image"
    New-Item -ItemType Directory -Force $dir | Out-Null
    Copy-Item (Join-Path $Image "ifs.bin"), (Join-Path $Image "disk-qemu") $dir -Force
  }
} elseif (Test-Path (Join-Path $here "image\ifs.bin")) { $dir = Join-Path $here "image" }
foreach ($f in "ifs.bin", "disk-qemu") {
  if (-not (Test-Path (Join-Path $dir $f))) { throw "no $f in ${dir}: pass -Image <dir> (see the comment at the top)" }
}
$net = "user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22,hostfwd=tcp:127.0.0.1:33337-:33337,hostfwd=tcp:127.0.0.1:8080-:8080"
$disk = Join-Path $dir 'disk-qemu'
if ($Arch -eq "aarch64le") {
  # mkqnximage's --aarch64-version=8.2 preset; the virt board's devices are virtio-mmio ("-device" names)
  $qargs = @(
    "-accel", $Accel,
    "-machine", "virt-7.2", "-cpu", "cortex-a76", "-smp", "2", "-m", "512M",
    "-kernel", (Join-Path $dir "ifs.bin"),
    "-drive", "file=$disk,format=raw,if=none,id=drv0", "-device", "virtio-blk-device,drive=drv0",
    "-netdev", $net, "-device", "virtio-net-device,netdev=net0",
    "-device", "virtio-rng-device",
    "-display", "none", "-serial", "file:console.log", "-monitor", "none"
  )
} else {
  $qargs = @(
    "-accel", $Accel,
    "-machine", "pc", "-cpu", "max", "-smp", "2", "-m", "512M",
    "-kernel", (Join-Path $dir "ifs.bin"),
    "-drive", "file=$disk,format=raw,if=ide,id=drv0",
    "-netdev", $net, "-device", "virtio-net-pci,netdev=net0",
    "-device", "virtio-rng-pci",
    "-display", "none", "-serial", "file:console.log", "-monitor", "none"
  )
}
if ($Audio -ne "none") {
  if ($Audio -eq "wav") { $qargs += @("-audiodev", "wav,id=snd0,path=guest-out.wav") }
  elseif ($Audio -eq "silent") { $qargs += @("-audiodev", "none,id=snd0") }
  else                  { $qargs += @("-audiodev", "dsound,id=snd0") }
  if ($AudioOpts) { $qargs[-1] += ",$AudioOpts" }
  # QNX has no PCI support for the virt board: there the sound card is a modern (virtio 1.0) virtio-mmio
  # device, found by the driver through VSND_MMIO (target/io-snd-run.sh).
  if ($Card -eq "virtio" -and $Arch -eq "aarch64le") { $qargs += @("-global", "virtio-mmio.force-legacy=false", "-device", "virtio-sound-device,audiodev=snd0") }
  elseif ($Card -eq "virtio") { $qargs += @("-device", "virtio-sound-pci,audiodev=snd0") }
  elseif ($Card -eq "usb") { $qargs += @("-device", "piix3-usb-uhci,id=uhci", "-device", "usb-audio,audiodev=snd0,bus=uhci.0") }
  else                 { $qargs += @("-device", "ich9-intel-hda,msi=off", "-device", "hda-duplex,audiodev=snd0") }
}
# Windows PowerShell's Start-Process joins arguments with spaces without quoting them: quote paths with spaces.
$qargs = $qargs | ForEach-Object { if ($_ -match ' ') { '"' + $_ + '"' } else { $_ } }
# A console.log left by an earlier VM would look like this one booting.
Remove-Item console.log -ErrorAction SilentlyContinue
$p = Start-Process -FilePath $Qemu -ArgumentList $qargs -PassThru -WindowStyle Hidden -RedirectStandardError qemu-stderr.log
# TCG runs the guest's CPUs as host threads: when Windows runs other work first, a guest block takes longer
# and the hearing-guard plays more fallback blocks (measured: 3.9% of blocks at Normal, 2.5% at High).
try { $p.PriorityClass = 'High' } catch { "could not raise QEMU's priority: $_" }
Start-Sleep -Seconds 2
if ($p.HasExited) {
  Remove-Item qemu.pid -ErrorAction SilentlyContinue
  throw "QEMU exited at once (code $($p.ExitCode)): $(Get-Content qemu-stderr.log -Raw)"
}
$p.Id | Set-Content qemu.pid
"QEMU started, pid $($p.Id); console: $(Join-Path $here 'console.log'); stop with Stop-Process -Id $($p.Id)"
} finally { Pop-Location }
