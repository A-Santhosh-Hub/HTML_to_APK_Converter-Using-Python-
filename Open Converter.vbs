Option Explicit
Dim shell, files, script
Set shell = CreateObject("WScript.Shell")
Set files = CreateObject("Scripting.FileSystemObject")
script = Chr(34) & files.BuildPath(files.GetParentFolderName(WScript.ScriptFullName), "desktop.py") & Chr(34)
On Error Resume Next
shell.Run "pythonw.exe " & script, 1, False
If Err.Number <> 0 Then
    Err.Clear
    shell.Run "pyw.exe -3 " & script, 1, False
End If
If Err.Number <> 0 Then
    shell.Popup "Install Python 3.10 or later with Tcl/Tk support and add it to PATH.", 0, "HTML to APK Builder", 16
End If
