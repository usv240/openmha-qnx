# Helpers for the QNX VM (root@127.0.0.1:2222, key ~/.ssh/qnx_vm).
#   .\qssh.ps1 run "uname -a"            run a command
#   .\qssh.ps1 put local.file /data/x    copy a file to the VM
#   .\qssh.ps1 get /data/x local.file    copy a file from the VM
param([Parameter(Mandatory)][ValidateSet('run','put','get')][string]$Op, [string]$A, [string]$B)
$key = "$env:USERPROFILE\.ssh\qnx_vm"
$opts = @('-i', $key, '-o', 'StrictHostKeyChecking=no', '-o', 'UserKnownHostsFile=NUL', '-o', 'BatchMode=yes',
          '-o', 'ConnectTimeout=30', '-c', 'aes128-ctr', '-o', 'MACs=hmac-sha2-256', '-o', 'LogLevel=ERROR')
switch ($Op) {
  'run' { & ssh @opts -p 2222 root@127.0.0.1 $A }
  'put' { & scp @opts -P 2222 -O $A "root@127.0.0.1:$B" }
  'get' { & scp @opts -P 2222 -O "root@127.0.0.1:$A" $B }
}
exit $LASTEXITCODE
