{
  Builds OoTLink.esp: the Hylian (Adult) race for Link.
  - race copied from WoodElfRace (keeps behaviour, skeleton, attacks, dialogue checks)
  - Link's body as the race skin (ARMO + ARMA, body/hands/forearms/feet/calves slots)
  - Link's face, mouth/teeth, eyes, brows, hair (+ lashes as an extra part) as head parts with
    their expression .tri files; these are the race's default head parts
  Writes a buildLog to X:\OoTLinkSkyrim\work\xedit_build_log.txt
  Run: SSEEdit.exe -IKnowWhatImDoing -autoexit -script:"...\build_oot_link.pas"
}
unit userscript;

const
  PLUGIN_NAME = 'OoTLink.esp';
  LOGFILE = 'X:\OoTLinkSkyrim\work\xedit_build_log.txt';
  MESH = 'oot\link\adult\';

var
  buildLog: TStringList;
  outFile, skyrimFile: IInterface;
  headIds: array[0..4] of Cardinal;
  presetId: Cardinal;

procedure OL_Log(s: string);
begin
  buildLog.Add(s);
  AddMessage('OOTLINK: ' + s);
end;

function OL_FID(rec: IInterface): Cardinal;
{ form ID as stored in our file: own records use index = master count; master records keep their ID }
begin
  if SameText(GetFileName(GetFile(rec)), PLUGIN_NAME) then
    Result := (MasterCount(outFile) shl 24) or (GetLoadOrderFormID(rec) and $00FFFFFF)
  else
    Result := GetLoadOrderFormID(rec);
end;

function OL_FindFile(name: string): IInterface;
var i: integer;
begin
  Result := nil;
  for i := 0 to FileCount - 1 do
    if SameText(GetFileName(FileByIndex(i)), name) then begin
      Result := FileByIndex(i);
      Exit;
    end;
end;

function OL_NewRecord(sig, edid: string): IInterface;
var g: IInterface;
begin
  g := GroupBySignature(outFile, sig);
  if not Assigned(g) then g := Add(outFile, sig, True);
  Result := Add(g, sig, True);
  SetEditorID(Result, edid);
  OL_Log('created ' + sig + ' ' + edid + ' [' + IntToHex(GetLoadOrderFormID(Result), 8) + ']');
end;

procedure OL_SetModel(rec: IInterface; container, sig, path: string);
var m: IInterface;
begin
  m := Add(rec, container, True);
  if not Assigned(m) then begin OL_Log('  !! could not add ' + container); Exit; end;
  SetElementEditValues(rec, container + '\' + sig, path);
  OL_Log('  ' + container + ' = ' + GetElementEditValues(rec, container + '\' + sig));
end;

function OL_HeadPart(edid, full: string; partType, flags: integer; nif, tri: string; races: IInterface): IInterface;
var r, parts, p: IInterface;
begin
  r := OL_NewRecord('HDPT', edid);
  Add(r, 'FULL', True); SetElementEditValues(r, 'FULL', full);
  OL_SetModel(r, 'Model', 'MODL', MESH + nif);
  Add(r, 'DATA', True); SetElementNativeValues(r, 'DATA', flags);
  Add(r, 'PNAM', True); SetElementNativeValues(r, 'PNAM', partType);
  if tri <> '' then begin
    parts := Add(r, 'Parts', True);
    p := ElementByIndex(parts, 0);
    SetElementNativeValues(p, 'NAM0', 1);           { 1 = Tri (expressions) }
    SetElementEditValues(p, 'NAM1', MESH + tri);
    OL_Log('  parts: ' + GetElementEditValues(p, 'NAM0') + ' ' + GetElementEditValues(p, 'NAM1'));
  end;
  Add(r, 'RNAM', True); SetElementNativeValues(r, 'RNAM', OL_FID(races));
  OL_Log('  type=' + GetElementEditValues(r, 'PNAM') + ' flags=' + GetElementEditValues(r, 'DATA') + ' races=' + GetElementEditValues(r, 'RNAM'));
  Result := r;
end;

procedure OL_FixHeadData(e: IInterface);
{ walk the race record; every HEAD entry gets Link's part for its INDX slot; drop race presets }
var i, idx: integer; c, cont: IInterface;
begin
  for i := ElementCount(e) - 1 downto 0 do begin
    c := ElementByIndex(e, i);
    if Pos('Race Presets', Name(c)) = 1 then begin
      while ElementCount(c) > 1 do Remove(ElementByIndex(c, ElementCount(c) - 1));
      SetNativeValue(ElementByIndex(c, 0), presetId);
      OL_Log('  ' + Path(c) + ' = ' + GetEditValue(ElementByIndex(c, 0)));
      Continue;
    end;
    if Signature(c) = 'HEAD' then begin
      cont := GetContainer(c);
      idx := GetElementNativeValues(cont, 'INDX');
      if (idx >= 0) and (idx <= 4) and (headIds[idx] <> 0) then begin
        SetNativeValue(c, headIds[idx]);
        OL_Log('  ' + Path(c) + ' [INDX ' + IntToStr(idx) + '] = ' + GetEditValue(c));
      end;
    end else if ElementCount(c) > 0 then
      OL_FixHeadData(c);
  end;
end;

function Initialize: integer;
var
  woodElf, race, races, skin, skinAA, head, mouth, eyes, brows, hair, lashes, armatures, hn, preset, presetSrc, hp: IInterface;
  i: integer;
begin
  Result := 0;
  buildLog := TStringList.Create;
  try
    skyrimFile := OL_FindFile('Skyrim.esm');
    if not Assigned(skyrimFile) then begin OL_Log('ERROR: Skyrim.esm not loaded'); Exit; end;
    woodElf := MainRecordByEditorID(GroupBySignature(skyrimFile, 'RACE'), 'WoodElfRace');
    if not Assigned(woodElf) then begin OL_Log('ERROR: WoodElfRace not found'); Exit; end;

    outFile := OL_FindFile(PLUGIN_NAME);
    if Assigned(outFile) then begin OL_Log('ERROR: ' + PLUGIN_NAME + ' already loaded; delete it first'); Exit; end;
    outFile := AddNewFileName(PLUGIN_NAME, False);
    AddMasterIfMissing(outFile, 'Skyrim.esm');
    OL_Log('outFile ' + GetFileName(outFile));

    { race first (copied from Wood Elf), so the form list and skin can point at it }
    race := wbCopyElementToFile(woodElf, outFile, True, True);
    SetEditorID(race, 'OoTLink_HylianAdultRace');
    SetElementEditValues(race, 'FULL', 'Hylian (Adult)');
    SetElementEditValues(race, 'DESC', 'The Hero of Time, grown. Raised among the Kokiri, he wields the Master Sword.');
    OL_Log('race ' + Name(race));

    races := OL_NewRecord('FLST', 'OoTLink_AdultRaces');
    Add(races, 'FormIDs', True);
    SetNativeValue(ElementByIndex(ElementByPath(races, 'FormIDs'), 0), OL_FID(race));
    OL_Log('  list: ' + GetEditValue(ElementByIndex(ElementByPath(races, 'FormIDs'), 0)));

    { head parts: 1 face, 0 misc, 2 eyes, 6 brows, 3 hair. DATA flags: 1 playable, 2 male, 4 female, 8 extra part }
    lashes := OL_HeadPart('OoTLink_AdultLashes', 'Link Lashes', 0, 14, 'linkadult_lashes.nif', 'linkadult_lashes.tri', races);
    head := OL_HeadPart('OoTLink_AdultHead', 'Link', 1, 7, 'linkadult_head.nif', 'linkadult_head.tri', races);
    hn := Add(head, 'HNAM', True);
    SetNativeValue(ElementByIndex(ElementByPath(head, 'Extra Parts'), 0), OL_FID(lashes));
    OL_Log('  extra part: ' + GetEditValue(ElementByIndex(ElementByPath(head, 'Extra Parts'), 0)));
    mouth := OL_HeadPart('OoTLink_AdultTeeth', 'Link Teeth', 0, 7, 'linkadult_teeth.nif', 'linkadult_teeth.tri', races);
    eyes := OL_HeadPart('OoTLink_AdultEyes', 'Link Eyes', 2, 7, 'linkadult_eyes.nif', 'linkadult_eyes.tri', races);
    brows := OL_HeadPart('OoTLink_AdultBrows', 'Link Brows', 6, 7, 'linkadult_brows.nif', 'linkadult_brows.tri', races);
    hair := OL_HeadPart('OoTLink_AdultHair', 'Link Hair', 3, 7, 'linkadult_hair.nif', '', races);
    headIds[0] := OL_FID(head);
    headIds[1] := OL_FID(mouth);
    headIds[2] := OL_FID(eyes);
    headIds[3] := OL_FID(brows);
    headIds[4] := OL_FID(hair);

    { skin: body 32, hands 33, forearms 34, feet 37, calves 38 }
    skinAA := OL_NewRecord('ARMA', 'OoTLink_AdultSkinAA');
    Add(skinAA, 'BOD2', True);
    SetElementNativeValues(skinAA, 'BOD2\First Person Flags', $19C);
    SetElementNativeValues(skinAA, 'BOD2\Armor Type', 2);
    Add(skinAA, 'RNAM', True); SetElementNativeValues(skinAA, 'RNAM', OL_FID(race));
    Add(skinAA, 'DNAM', True);
    OL_SetModel(skinAA, 'Male world model', 'MOD2', MESH + 'linkadult_body.nif');
    OL_SetModel(skinAA, 'Female world model', 'MOD3', MESH + 'linkadult_body.nif');
    OL_Log('  slots=' + GetElementEditValues(skinAA, 'BOD2\First Person Flags') + ' race=' + GetElementEditValues(skinAA, 'RNAM'));

    skin := OL_NewRecord('ARMO', 'OoTLink_AdultSkin');
    SetElementNativeValues(skin, 'Record Header\Record Flags', 4);   { non-playable }
    Add(skin, 'BOD2', True);
    SetElementNativeValues(skin, 'BOD2\First Person Flags', $19C);
    SetElementNativeValues(skin, 'BOD2\Armor Type', 2);
    Add(skin, 'RNAM', True); SetElementNativeValues(skin, 'RNAM', OL_FID(race));
    armatures := Add(skin, 'Armature', True);
    SetNativeValue(ElementByIndex(armatures, 0), OL_FID(skinAA));
    OL_Log('  armature: ' + GetEditValue(ElementByIndex(armatures, 0)));

    { Link's character-creation preset (race menu builds the head from a preset) }
    presetSrc := MainRecordByEditorID(GroupBySignature(skyrimFile, 'NPC_'), 'WoodElfMalePreset01');
    if not Assigned(presetSrc) then begin OL_Log('ERROR: WoodElfMalePreset01 not found'); Exit; end;
    preset := wbCopyElementToFile(presetSrc, outFile, True, True);
    SetEditorID(preset, 'OoTLink_AdultPreset');
    SetElementEditValues(preset, 'FULL', 'Link');
    SetElementNativeValues(preset, 'RNAM', OL_FID(race));
    hp := ElementByPath(preset, 'Head Parts');
    if not Assigned(hp) then begin OL_Log('ERROR: preset has no Head Parts'); Exit; end;
    while ElementCount(hp) < 5 do ElementAssign(hp, HighInteger, nil, False);
    while ElementCount(hp) > 5 do Remove(ElementByIndex(hp, ElementCount(hp) - 1));
    for i := 0 to 4 do SetNativeValue(ElementByIndex(hp, i), headIds[i]);
    presetId := OL_FID(preset);
    OL_Log('preset ' + Name(preset) + ' race=' + GetElementEditValues(preset, 'RNAM'));
    for i := 0 to ElementCount(hp) - 1 do OL_Log('  head part ' + GetEditValue(ElementByIndex(hp, i)));

    { race: skin + head parts }
    SetElementNativeValues(race, 'WNAM', OL_FID(skin));
    OL_Log('race skin = ' + GetElementEditValues(race, 'WNAM'));
    OL_FixHeadData(race);
    OL_Log('DONE');
  finally
    buildLog.SaveToFile(LOGFILE);
    buildLog.Free;
  end;
end;

end.
