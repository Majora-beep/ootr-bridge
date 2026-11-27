unit userscript;
function Initialize: integer;
var f, g, r: IInterface;
begin
  f := AddNewFileName('OoTLink_SaveTest.esp', True);
  AddMasterIfMissing(f, 'Skyrim.esm');
  g := Add(f, 'GLOB', True);
  r := Add(g, 'GLOB', True);
  SetEditorID(r, 'OoTLinkSaveTest');
  AddMessage('TEST: created ' + Name(r));
  Result := 0;
end;
end.
