; Painted Access installer: one window with the game folder (found through Steam when it can be),
; Browse, Install, Uninstall and Cancel. No Apps entry and no separate uninstaller: this same exe
; removes the mod. The in-game updater runs it silently with /DIR (see src/update/).
;
; Build: iscc /DMyVersion=1.2.3 /DBuildDir=<folder with version.dll, version.pdb> installer\paintedaccess.iss
; (tools\package.ps1 does this.)

#ifndef MyVersion
  #define MyVersion "0.0.0-dev"
#endif
#ifndef BuildDir
  #define BuildDir "..\build\Release"
#endif
#ifndef OutputDir
  #define OutputDir "..\out"
#endif

#define GameExe "Sandfall\Binaries\Win64\SandFall-Win64-Shipping.exe"
#define BinDir "Sandfall\Binaries\Win64"
#define SteamAppId "1903340"

[Setup]
AppId=PaintedAccess
AppName=Painted Access
AppVersion={#MyVersion}
AppVerName=Painted Access {#MyVersion}
AppPublisher=Painted Access
; Replaced in InitializeWizard by the folder Steam reports, or left empty for the player.
DefaultDirName={autopf}\Steam\steamapps\common\Expedition 33
AppendDefaultDirName=no
UsePreviousAppDir=no
DirExistsWarning=no
DisableWelcomePage=yes
DisableReadyPage=yes
DisableFinishedPage=yes
DisableProgramGroupPage=yes
Uninstallable=no
CreateUninstallRegKey=no
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename=PaintedAccess-Setup-{#MyVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=classic
WizardSizePercent=100
CloseApplications=yes
RestartApplications=no
SetupLogging=yes
VersionInfoVersion={#Copy(MyVersion, 1, Pos("-", MyVersion + "-") - 1)}
VersionInfoProductName=Painted Access
VersionInfoDescription=Painted Access installer

[Messages]
WizardSelectDir=Game folder
SelectDirDesc=Where is Clair Obscur: Expedition 33 installed?
SelectDirLabel3=Painted Access goes into the game's folder: the one that holds the Sandfall folder.
SelectDirBrowseLabel=The folder below was found through Steam. If it's empty or wrong, type the game's folder or choose Browse.
SetupWindowTitle=Painted Access {#MyVersion}

[Files]
; Only version.dll lies among the game's files, where Windows looks for it.
Source: "{#BuildDir}\version.dll"; DestDir: "{app}\{#BinDir}"; Flags: ignoreversion
Source: "{#BuildDir}\version.pdb"; DestDir: "{app}\{#BinDir}\paintedaccess"; Flags: ignoreversion
Source: "..\third_party\prism\prism.dll"; DestDir: "{app}\{#BinDir}\paintedaccess"; Flags: ignoreversion
; The sounds: a player may swap any of them, and a changed one is kept (SoundIsOurs). sounds.txt lists
; them as shipped (tools\sound-list.ps1), for the next install to compare with.
Source: "{#BuildDir}\sounds\*.wav"; DestDir: "{app}\{#BinDir}\paintedaccess\sounds"; Flags: ignoreversion; Check: SoundIsOurs
Source: "{#BuildDir}\sounds\readme.txt"; DestDir: "{app}\{#BinDir}\paintedaccess\sounds"; Flags: ignoreversion
Source: "{#BuildDir}\sounds.txt"; DestDir: "{app}\{#BinDir}\paintedaccess"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}\{#BinDir}\paintedaccess"; Flags: ignoreversion
Source: "..\CHANGES.md"; DestDir: "{app}\{#BinDir}\paintedaccess"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}\{#BinDir}\paintedaccess\licenses"; Flags: ignoreversion
Source: "..\LICENSE-EXCEPTION.md"; DestDir: "{app}\{#BinDir}\paintedaccess\licenses"; Flags: ignoreversion
Source: "..\third_party\prism\NOTICE"; DestDir: "{app}\{#BinDir}\paintedaccess\licenses\prism"; Flags: ignoreversion
Source: "..\third_party\prism\LICENSES\*"; DestDir: "{app}\{#BinDir}\paintedaccess\licenses\prism"; Flags: ignoreversion recursesubdirs
Source: "..\third_party\minhook\LICENSE.txt"; DestDir: "{app}\{#BinDir}\paintedaccess\licenses\minhook"; Flags: ignoreversion

[InstallDelete]
; Where they were up to 0.2.0.
Type: files; Name: "{app}\{#BinDir}\paintedaccess\LICENSE"
Type: files; Name: "{app}\{#BinDir}\paintedaccess\LICENSE-EXCEPTION.md"

[Code]
var
  UninstallButton: TNewButton;
  MapsPanel: TPanel;
  MapsBefore, MapsPlaying, MapsNo: TNewRadioButton;  { one answer about the ready-made maps }
  Removed: Boolean;
  ChangedSounds: String;  { "|edge.wav|jump.wav|": the ones the player changed, set as installing starts }

function BinPath(Dir: String): String;
begin
  Result := AddBackslash(Dir) + '{#BinDir}';
end;

{ A Painted Access version.dll: its code holds the mod's own startup log line. Another mod may
  ship a version.dll too, and that one is never replaced without asking, nor removed. }
function IsOurDll(Path: String): Boolean;
var
  Bytes: AnsiString;
begin
  Result := FileExists(Path) and LoadStringFromFile(Path, Bytes) and (Pos('Painted Access starting', Bytes) > 0);
end;

{ The WAVs in the sounds folder that aren't as the mod shipped them, as "|edge.wav|jump.wav|". Without
  a list of what was shipped, every one counts as changed. }
function FindChangedSounds(Bin: String): String;
var
  Shipped: TArrayOfString;
  Rec: TFindRec;
  Line: String;
  I: Integer;
  Ours: Boolean;
begin
  Result := '|';
  if not LoadStringsFromFile(Bin + '\paintedaccess\sounds.txt', Shipped) then SetArrayLength(Shipped, 0);
  if not FindFirst(Bin + '\paintedaccess\sounds\*.wav', Rec) then Exit;
  try
    repeat
      Ours := False;
      try
        Line := Lowercase(GetSHA256OfFile(Bin + '\paintedaccess\sounds\' + Rec.Name) + '  ' + Rec.Name);
        for I := 0 to GetArrayLength(Shipped) - 1 do
          if Lowercase(Trim(Shipped[I])) = Line then Ours := True;
      except
        Log('Could not read the sound ' + Rec.Name + ', so it is kept.');
      end;
      if not Ours then Result := Result + Lowercase(Rec.Name) + '|';
    until not FindNext(Rec);
  finally
    FindClose(Rec);
  end;
end;

{ For each sound being installed: False keeps the player's. }
function SoundIsOurs(): Boolean;
begin
  Result := Pos('|' + Lowercase(ExtractFileName(CurrentFileName)) + '|', ChangedSounds) = 0;
end;

function HasGame(Dir: String): Boolean;
begin
  Result := (Dir <> '') and FileExists(AddBackslash(Dir) + '{#GameExe}');
end;

{ The value of a "key" "value" line in Steam's text files (libraryfolders.vdf, appmanifest). }
function VdfValue(Line, Key: String): String;
var
  P: Integer;
begin
  Result := '';
  P := Pos('"' + Key + '"', Lowercase(Line));
  if P = 0 then Exit;
  Line := Copy(Line, P + Length(Key) + 2, MaxInt);
  P := Pos('"', Line);
  if P = 0 then Exit;
  Line := Copy(Line, P + 1, MaxInt);
  P := Pos('"', Line);
  if P = 0 then Exit;
  Result := Copy(Line, 1, P - 1);
  StringChangeEx(Result, '\\', '\', True);
end;

{ The game's folder in the Steam library that holds it, or '' (the same search as tools\game-dir.ps1). }
function FindGameDir(): String;
var
  Steam, Lib, Dir: String;
  Libraries, Lines: TArrayOfString;
  I, J, N: Integer;
begin
  Result := '';
  if not RegQueryStringValue(HKCU, 'Software\Valve\Steam', 'SteamPath', Steam) then Exit;
  StringChangeEx(Steam, '/', '\', True);
  N := 1;
  SetArrayLength(Libraries, 1);
  Libraries[0] := Steam;
  if LoadStringsFromFile(AddBackslash(Steam) + 'steamapps\libraryfolders.vdf', Lines) then
    for I := 0 to GetArrayLength(Lines) - 1 do begin
      Lib := VdfValue(Lines[I], 'path');
      if Lib <> '' then begin
        SetArrayLength(Libraries, N + 1);
        Libraries[N] := Lib;
        N := N + 1;
      end;
    end;
  for I := 0 to N - 1 do
    if LoadStringsFromFile(AddBackslash(Libraries[I]) + 'steamapps\appmanifest_{#SteamAppId}.acf', Lines) then
      for J := 0 to GetArrayLength(Lines) - 1 do begin
        Dir := VdfValue(Lines[J], 'installdir');
        if Dir <> '' then begin
          Dir := AddBackslash(Libraries[I]) + 'steamapps\common\' + Dir;
          if HasGame(Dir) then begin
            Result := Dir;
            Exit;
          end;
        end;
      end;
end;

function DirGivenOnCommandLine(): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
    if Pos('/DIR=', Uppercase(ParamStr(I))) = 1 then Result := True;
end;

procedure UpdateUninstallButton();
begin
  UninstallButton.Enabled := IsOurDll(BinPath(WizardForm.DirEdit.Text) + '\version.dll');
end;

{ The player's answer about the ready-made maps (src/core/map_list.h). The mod downloads them itself, once the game runs. }
function MapsFile(Dir: String): String;
begin
  Result := BinPath(Dir) + '\paintedaccess\data\maps.txt';
end;

{ Whether that file has this line, whatever its spacing. }
function MapsLine(Dir, Wanted: String): Boolean;
var
  Lines: TArrayOfString;
  Line: String;
  I: Integer;
begin
  Result := False;
  if not LoadStringsFromFile(MapsFile(Dir), Lines) then Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    Line := Lowercase(Lines[I]);
    StringChangeEx(Line, ' ', '', True);
    if Line = Wanted then Result := True;
  end;
end;

{ An answer given before in this folder; otherwise the game waits for them. }
procedure UpdateMapsChoice();
var
  Dir: String;
begin
  Dir := WizardForm.DirEdit.Text;
  if MapsLine(Dir, 'wanted=no') then MapsNo.Checked := True
  else if MapsLine(Dir, 'when=playing') then MapsPlaying.Checked := True
  else MapsBefore.Checked := True;
end;

procedure SaveMapsAnswer(Dir: String);
var
  Text: String;
begin
  if MapsNo.Checked then
    Text := 'wanted = no'
  else begin
    if MapsBefore.Checked then Text := 'when = before' else Text := 'when = playing';
    Text := 'wanted = yes' + #13#10 + Text;
    if MapsLine(Dir, 'complete=yes') then Text := Text + #13#10 + 'complete = yes';
  end;
  ForceDirectories(ExtractFileDir(MapsFile(Dir)));
  if not SaveStringToFile(MapsFile(Dir), Text + #13#10 + 'asked = {#MyVersion}' + #13#10, False) then
    Log('Could not save the answer about the maps.');
end;

procedure DirEditChange(Sender: TObject);
begin
  UpdateUninstallButton();
  UpdateMapsChoice();
end;

{ Browse opens Windows' own folder picker: screen readers don't give the level or position in the
  folder tree Inno Setup draws itself. }
procedure BrowseClick(Sender: TObject);
var
  Dir: String;
begin
  Dir := WizardForm.DirEdit.Text;
  if BrowseForFolder('Choose the game''s folder, the one that holds the Sandfall folder.', Dir, False) then
    WizardForm.DirEdit.Text := Dir;
end;

procedure DeleteIfThere(Path: String; var Failed: Boolean);
begin
  if FileExists(Path) and not DeleteFile(Path) then Failed := True;
end;

{ Removes the sounds that are as shipped, and the folder if nothing else is in it. }
procedure RemoveOurSounds(Bin, Changed: String; var Failed: Boolean);
var
  Shipped: TArrayOfString;
  Name: String;
  I: Integer;
begin
  if LoadStringsFromFile(Bin + '\paintedaccess\sounds.txt', Shipped) then
    for I := 0 to GetArrayLength(Shipped) - 1 do begin
      Name := ExtractFileName(Copy(Trim(Shipped[I]), 67, MaxInt));  { after the 64-digit hash and two spaces }
      if (Name <> '') and (Pos('|' + Lowercase(Name) + '|', Changed) = 0) then
        DeleteIfThere(Bin + '\paintedaccess\sounds\' + Name, Failed);
    end;
  DeleteIfThere(Bin + '\paintedaccess\sounds\readme.txt', Failed);
  RemoveDir(Bin + '\paintedaccess\sounds');
end;

procedure UninstallButtonClick(Sender: TObject);
var
  Bin, Folder, Question: String;
  Failed: Boolean;
begin
  Bin := BinPath(WizardForm.DirEdit.Text);
  Folder := Bin + '\paintedaccess';
  if not IsOurDll(Bin + '\version.dll') then begin
    MsgBox('Painted Access isn''t installed in that folder.', mbInformation, MB_OK);
    Exit;
  end;
  if MsgBox('Remove Painted Access from this game folder?', mbConfirmation, MB_YESNO or MB_DEFBUTTON2) <> IDYES then Exit;
  Failed := False;
  { By name, not the whole folder: the player's settings, marks and changed sounds are in it. }
  DeleteIfThere(Bin + '\version.dll', Failed);
  DeleteIfThere(Folder + '\version.pdb', Failed);
  DeleteIfThere(Folder + '\prism.dll', Failed);
  DeleteIfThere(Folder + '\paintedaccess-update.txt', Failed);
  DeleteIfThere(Folder + '\paintedaccess-install.log', Failed);
  DeleteIfThere(Folder + '\data\update.txt', Failed);
  DeleteIfThere(Folder + '\data\maps.txt', Failed);
  { The downloaded maps, and a download that broke off. }
  DelTree(Folder + '\maps\*.map', False, True, False);
  DelTree(Folder + '\maps\*.part', False, True, False);
  RemoveDir(Folder + '\maps');
  RemoveOurSounds(Bin, FindChangedSounds(Bin), Failed);
  DeleteIfThere(Folder + '\sounds.txt', Failed);
  DeleteIfThere(Folder + '\README.md', Failed);
  DeleteIfThere(Folder + '\CHANGES.md', Failed);
  DeleteIfThere(Folder + '\LICENSE', Failed);
  DeleteIfThere(Folder + '\LICENSE-EXCEPTION.md', Failed);
  if DirExists(Folder + '\licenses') then DelTree(Folder + '\licenses', True, True, True);
  if Failed then begin
    MsgBox('Some files could not be removed. Close the game and try again.', mbError, MB_OK);
    UpdateUninstallButton();
    Exit;
  end;
  Question := 'Also delete your Painted Access settings, marks, explored places and log?';
  if DirExists(Folder + '\sounds') then
    Question := 'Also delete your Painted Access settings, marks, explored places and log, and the sounds you changed or added?';
  if MsgBox(Question, mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then begin
    DeleteIfThere(Folder + '\paintedaccess.ini', Failed);
    DeleteIfThere(Folder + '\paintedaccess.log', Failed);
    { In the folder itself up to 0.2.0; the mod moves them into data when it next runs. }
    DeleteIfThere(Folder + '\paintedaccess_marks.txt', Failed);
    DeleteIfThere(Folder + '\paintedaccess_entrances.txt', Failed);
    DeleteIfThere(Folder + '\paintedaccess_hidden.txt', Failed);
    DeleteIfThere(Folder + '\paintedaccess_numbers.txt', Failed);
    DeleteIfThere(Folder + '\paintedaccess_places.txt', Failed);
    DeleteIfThere(Folder + '\data\marks.txt', Failed);
    DeleteIfThere(Folder + '\data\entrances.txt', Failed);
    DeleteIfThere(Folder + '\data\hidden.txt', Failed);
    DeleteIfThere(Folder + '\data\numbers.txt', Failed);
    DeleteIfThere(Folder + '\data\places.txt', Failed);
    if DirExists(Folder + '\explored') then DelTree(Folder + '\explored', True, True, True);
    if DirExists(Folder + '\sounds') then DelTree(Folder + '\sounds', True, True, True);
  end;
  RemoveDir(Folder + '\data');  { only if it's empty, this and the next }
  RemoveDir(Folder);
  MsgBox('Painted Access is removed.', mbInformation, MB_OK);
  Removed := True;
  WizardForm.Close;
end;

function AddMapsButton(Caption: String; Row: Integer): TNewRadioButton;
begin
  Result := TNewRadioButton.Create(WizardForm);
  Result.Parent := MapsPanel;
  Result.Caption := Caption;
  Result.Left := 0;
  Result.Top := ScaleY(20 * Row);
  Result.Width := MapsPanel.Width;
  Result.Height := ScaleY(17);
  Result.TabOrder := Row;
end;

procedure InitializeWizard();
begin
  { Prefill the folder, unless the updater passed one with /DIR. }
  if not DirGivenOnCommandLine() then
    WizardForm.DirEdit.Text := FindGameDir();
  WizardForm.DiskSpaceLabel.Visible := False;

  UninstallButton := TNewButton.Create(WizardForm);
  UninstallButton.Parent := WizardForm;
  UninstallButton.Caption := '&Uninstall';
  UninstallButton.Left := WizardForm.BackButton.Left;
  UninstallButton.Top := WizardForm.BackButton.Top;
  UninstallButton.Width := WizardForm.BackButton.Width;
  UninstallButton.Height := WizardForm.BackButton.Height;
  UninstallButton.OnClick := @UninstallButtonClick;
  { Why, and what the difference is: the mod's window explains it, and the readme. The captions have to do here. }
  { In a panel of their own: the arrow keys go round everything with the same parent, so on the page itself they went on to the
    folder's text box and Browse. }
  MapsPanel := TPanel.Create(WizardForm);
  MapsPanel.Parent := WizardForm.SelectDirPage;
  MapsPanel.BevelOuter := bvNone;
  MapsPanel.Caption := '';
  MapsPanel.Left := WizardForm.DirEdit.Left;
  MapsPanel.Top := WizardForm.DirEdit.Top + WizardForm.DirEdit.Height + ScaleY(12);
  MapsPanel.Width := WizardForm.SelectDirPage.Width - MapsPanel.Left;
  MapsPanel.Height := ScaleY(60);
  MapsPanel.TabOrder := WizardForm.DirBrowseButton.TabOrder + 1;
  MapsBefore := AddMapsButton('Download ready-made &maps before the game first starts (about 120 MB)', 0);
  MapsPlaying := AddMapsButton('Download the maps while you &play', 1);
  MapsNo := AddMapsButton('Don''t &download maps', 2);
  UpdateMapsChoice();

  WizardForm.DirEdit.OnChange := @DirEditChange;
  WizardForm.DirBrowseButton.OnClick := @BrowseClick;
  UpdateUninstallButton();
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpSelectDir then begin
    WizardForm.NextButton.Caption := SetupMessage(msgButtonInstall);
    UninstallButton.Visible := True;
    UninstallButton.TabOrder := WizardForm.NextButton.TabOrder + 1;
  end else
    UninstallButton.Visible := False;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Dll: String;
begin
  Result := True;
  if CurPageID <> wpSelectDir then Exit;
  if not HasGame(WizardDirValue) then begin
    SuppressibleMsgBox('That folder doesn''t contain Clair Obscur: Expedition 33. Choose the game''s folder, the one that holds the Sandfall folder.',
      mbError, MB_OK, IDOK);
    Result := False;
    Exit;
  end;
  Dll := BinPath(WizardDirValue) + '\version.dll';
  if FileExists(Dll) and not IsOurDll(Dll) then
    Result := SuppressibleMsgBox('The game folder already has a version.dll that isn''t Painted Access, probably from another mod. Replace it?',
      mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES;
end;

procedure CancelButtonClick(CurPageID: Integer; var Cancel, Confirm: Boolean);
begin
  { After Uninstall there is nothing to confirm. }
  if Removed then Confirm := False;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  { Before any file is copied, while the list from the last install is still there. }
  if CurStep = ssInstall then ChangedSounds := FindChangedSounds(BinPath(WizardDirValue));
  { The in-game updater installs silently: nobody has seen the question then. }
  if (CurStep = ssPostInstall) and not WizardSilent then SaveMapsAnswer(WizardDirValue);
  if (CurStep = ssDone) and not WizardSilent then
    MsgBox('Painted Access {#MyVersion} is installed. Have fun!', mbInformation, MB_OK);
end;
