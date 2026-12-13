[CmdletBinding(SupportsShouldProcess=$true)]
param([string]$WinampDir = (Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Winamp'),[switch]$Update,[switch]$Uninstall)
if($Uninstall -and $Update){throw 'Choose either update or uninstall.'}
$ErrorActionPreference='Stop'
$root=(Resolve-Path -LiteralPath $WinampDir).Path
$exe=Join-Path $root 'winamp.exe'
$plugins=Join-Path $root 'Plugins'
if(!(Test-Path -LiteralPath $exe -PathType Leaf) -or !(Test-Path -LiteralPath $plugins -PathType Container)){
 throw 'Winamp installation not found. Specify -WinampDir.'
}
$stream=[IO.File]::OpenRead($exe)
try {
 $reader=New-Object IO.BinaryReader($stream)
 $stream.Position=60
 $stream.Position=$reader.ReadUInt32()
 if($reader.ReadUInt32() -ne 17744 -or $reader.ReadUInt16() -ne 332){throw 'Requires Winamp x86.'}
} finally {$stream.Dispose()}
if(Get-Process winamp -ErrorAction SilentlyContinue | Where-Object {$_.Path -eq $exe}){
 throw 'Close this Winamp before installation.'
}
$dll=Join-Path $PSScriptRoot 'gen_lyrics.dll'
$target=Join-Path $plugins 'gen_lyrics.dll'
$expected=(Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash
if($Uninstall){
 if(!(Test-Path -LiteralPath $target)){Write-Output 'Already uninstalled.';return}
 if((Get-FileHash -LiteralPath $target).Hash -ne $expected){throw 'Different plug-in or version. Use its matching package.'}
 $backup=Join-Path $plugins ("LynxeonLyrics-disabled-"+[Guid]::NewGuid().ToString('N')+'.bak')
 if($PSCmdlet.ShouldProcess($target,'Uninstall Lynxeon Lyrics and keep DLL backup')){
  [IO.File]::Move($target,$backup)
  Write-Output "Uninstalled. Backup: $backup"
 }
 return
}
if(Test-Path -LiteralPath $target){
 $old=(Get-FileHash -LiteralPath $target).Hash
 if($old -eq $expected){Write-Output 'Already installed.'; return}
 $versions=@{
  '4FEAB460AA6F1D0A9ECC8C78DD78CD46D8193FFBF0756D78D28129159243F24D'='0.4.0-beta'
  'BB57749A6EF1135A7A820E07FE5967150EBAF28B5C11A2BD7FCFDDE3564AFD70'='0.3.3'
  '81971F96A3948F4B144AF1494B7A68F0C3BB3EF665AADCEEC9F46B4EB7D1C03E'='0.1'
  '6D7E011BB5759FB989668F4322E7EE471FC47D3942EB90CD9D08E9624FBFD8C1'='0.2'
  '23840A381301687B59D1772B75018ED5789ACA8216414B046AACBD3B98F62F0B'='0.3.1-tooltip'
  '8A3D56486FCC20D0DF173C9583926AEAF631F12F89E42B498214E66BA8F78F04'='0.3.1-grid'
  'CF7952D903406AC3752B62A3D1169FFCE2F30AB6836E8B32A3B63331EE609BED'='0.3.1-panel'
  '9083414031AE89A64B7E4381D7AE745EEFABBCD5888F6FD889005E83794B740D'='0.3.1-pixel'
  'F7A87807579EC86C2BC11A8C98899F933144533C7862AA6CD12A847CB2331B0E'='0.3.2'
  '2D399CC18996C8176074D555EA07E631ABD5060CC3F1B022D6B34A4200EC074E'='0.3.1'
  '984DC9182D4DC66CF7F04EA275FFE254309B920A4C6DDC83F2CF6ED4C6548F1C'='0.3'
 }
 $version=$versions[$old]
 if(!$Update -or !$version){
  throw 'Existing plug-in. For Lynxeon Lyrics 0.1 through 0.4.0-beta use -Update. For other plug-ins, move the old file out of Plugins first.'
 }
 if($PSCmdlet.ShouldProcess($target,"Back up Lynxeon Lyrics $version and install 0.4.0")){
  $token=[Guid]::NewGuid().ToString('N')
  $backup=Join-Path $plugins "LynxeonLyrics-$version-$token.bak"
  $pending=Join-Path $plugins "LynxeonLyrics-$token.tmp"
  [IO.File]::Copy($dll,$pending,$false)
  if((Get-FileHash -LiteralPath $pending).Hash -ne $expected){throw 'File verification failed.'}
  [IO.File]::Replace($pending,$target,$backup)
  Write-Output "Backup: $backup"
  if((Get-FileHash -LiteralPath $target).Hash -ne $expected){throw 'Update verification failed.'}
  Write-Output "Updated: $target"
 }
 return
}
if($PSCmdlet.ShouldProcess($target,'Install Lynxeon Lyrics')){
 [IO.File]::Copy($dll,$target,$false)
 if((Get-FileHash -LiteralPath $target).Hash -ne $expected){throw 'File verification failed.'}
 Write-Output "Installed: $target"
}
