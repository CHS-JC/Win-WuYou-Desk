# Wartet auf einen Auftrag von Claude und nennt ihn. Aufruf: .\zusammenarbeit\warten.ps1 -Auftrag 2 [-Minuten 50]
# Endcode 0: der Auftrag ist da. 1: noch nicht, einfach noch einmal aufrufen.
param([Parameter(Mandatory)][int]$Auftrag, [int]$Minuten = 50)
$zweig = 'claude/hopeful-hawking-o9gl6i'
$datei = 'zusammenarbeit/auftrag-{0:000}.md' -f $Auftrag
$ende = (Get-Date).AddMinutes($Minuten)
while ($true) {
    & git fetch --quiet origin $zweig
    if ($LASTEXITCODE -eq 0) {
        & git cat-file -e "FETCH_HEAD:$datei" 2>$null
        if ($LASTEXITCODE -eq 0) { Write-Output "Da: $datei. Jetzt: git merge --no-edit FETCH_HEAD"; exit 0 }
    }
    if ((Get-Date) -ge $ende) { Write-Output "Noch nicht da: $datei"; exit 1 }
    Start-Sleep -Seconds 60
}
