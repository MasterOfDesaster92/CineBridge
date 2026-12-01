# Stand-alone window that takes the focus (stands in for Kodi/Notepad). Logs what its text box receives.
param([int]$Seconds = 150)
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
$log = 'C:\Users\fabia\source\cinebridge-spikes\logs\focuswindow.txt'
$form = New-Object System.Windows.Forms.Form
$form.Text = 'CineBridge focus window'
$form.StartPosition = 'Manual'
$form.Location = New-Object Drawing.Point 2800, 1100
$form.Size = New-Object Drawing.Size 600, 300
$form.TopMost = $true
$box = New-Object System.Windows.Forms.TextBox
$box.Multiline = $true; $box.Dock = 'Fill'
$box.Add_TextChanged({ Set-Content -Path $log -Value $box.Text -Encoding utf8 })
$form.Controls.Add($box)
$timer = New-Object System.Windows.Forms.Timer
$timer.Interval = $Seconds * 1000
$timer.Add_Tick({ $form.Close() })
$timer.Start()
Add-Type -Namespace CB -Name Win -MemberDefinition '[DllImport("user32.dll")] public static extern bool ShowWindow(System.IntPtr h, int c);'
# the launcher hides the console; undo that for the form itself
$form.Add_Shown({ [void][CB.Win]::ShowWindow($form.Handle, 5); $form.Activate(); $box.Focus() | Out-Null })
[System.Windows.Forms.Application]::Run($form)
