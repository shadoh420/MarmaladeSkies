// SkyPicker: in-game menu for MarmaladeSkies. Needs a config with Core\Hud.cs (LastHope).
//
//   alt k         open or close (closing saves your settings)
//   up, down      choose a line
//   left, right   change it; the sky behind the menu changes as you go
//
// The arrow keys only belong to the picker while it is open.

$SkyPicker::KeyMod = "alt";
$SkyPicker::Key = "k";

$SkyPicker::W = 392;
$SkyPicker::H = 122;

// label, MarmaladeSkies::Get key, step, lowest, highest
$SkyPicker::Rows = 0;
function SkyPicker::Row(%label, %key, %step, %min, %max) {
	%i = $SkyPicker::Rows;
	$SkyPicker::Label[%i] = %label;
	$SkyPicker::Get[%i] = %key;
	$SkyPicker::Step[%i] = %step;
	$SkyPicker::Min[%i] = %min;
	$SkyPicker::Max[%i] = %max;
	$SkyPicker::Rows++;
}
SkyPicker::Row("Sky", "current", 1, 0, 0);
SkyPicker::Row("Custom skies", "enabled", 1, 0, 1);
SkyPicker::Row("Change every", "autocycle", 30, 0, 600);
SkyPicker::Row("Music reaction", "gain", 0.25, 0.25, 4);
SkyPicker::Row("Speed", "speed", 0.25, 0, 3);
SkyPicker::Row("Horizon fog", "horizonblend", 0.05, 0, 1);
SkyPicker::Row("Resolution", "skyquality", 25, 25, 100);

function SkyPicker::Text(%i) {
	%v = MarmaladeSkies::Get($SkyPicker::Get[%i]);
	if (%i == 0) {
		if (%v == 0)
			return "turn custom skies on first";
		return MarmaladeSkies::Get("name") @ "  (" @ %v @ " of " @ MarmaladeSkies::Get("count") @ ")";
	}
	if (%i == 1) {
		if (%v == 1)
			return "on";
		return "off";
	}
	if (%i == 2) {
		if (%v == 0)
			return "never";
		return %v @ " seconds";
	}
	if (%i == 6)
		return %v @ " percent";
	return floor(%v * 100 + 0.5) @ " percent";
}

function SkyPicker::Draw() {
	%labels = "";
	%values = "";
	for (%i = 0; %i < $SkyPicker::Rows; %i++) {
		%font = "<f1>";
		if (%i == $SkyPicker::Line)
			%font = "<f2>";
		%labels = %labels @ %font @ $SkyPicker::Label[%i] @ "\n";
		%values = %values @ %font @ SkyPicker::Text(%i) @ "\n";
	}
	Control::setValue("SkyPicker::Labels", %labels);
	Control::setValue("SkyPicker::Values", %values);
}

function SkyPicker::Move(%by) {
	$SkyPicker::Line += %by;
	if ($SkyPicker::Line < 0)
		$SkyPicker::Line = $SkyPicker::Rows - 1;
	if ($SkyPicker::Line >= $SkyPicker::Rows)
		$SkyPicker::Line = 0;
	SkyPicker::Draw();
}

function SkyPicker::Change(%by) {
	%i = $SkyPicker::Line;
	if (%i == 0) {
		if (%by > 0)
			MarmaladeSkies::Next();
		else
			MarmaladeSkies::Prev();
		SkyPicker::Draw();
		return;
	}
	%v = MarmaladeSkies::Get($SkyPicker::Get[%i]) + %by * $SkyPicker::Step[%i];
	if (%v < $SkyPicker::Min[%i])
		%v = $SkyPicker::Min[%i];
	if (%v > $SkyPicker::Max[%i])
		%v = $SkyPicker::Max[%i];
	if (%i == 1) {
		if (%v == 1)
			MarmaladeSkies::Enable();
		else
			MarmaladeSkies::Disable();
	}
	if (%i == 2)
		MarmaladeSkies::AutoCycle(%v);
	if (%i == 3)
		MarmaladeSkies::SetGain(%v);
	if (%i == 4)
		MarmaladeSkies::SetSpeed(%v);
	if (%i == 5)
		MarmaladeSkies::SetHorizonBlend(%v);
	if (%i == 6)
		MarmaladeSkies::SetSkyQuality(%v);
	SkyPicker::Draw();
}

// Redraws once a second while open: auto-cycle and loading skies change the list on their own.
function SkyPicker::Loop() {
	if (!$SkyPicker::KeysPushed)
		return;
	SkyPicker::Draw();
	Schedule::Add("SkyPicker::Loop();", 1);
}

function SkyPicker::Open() {
	if ($SkyPicker::KeysPushed)
		return;
	$SkyPicker::KeysPushed = true;
	// Until the HUD has been moved and saved once, place it low in the middle of the screen.
	if ($pref::hudPositions["SkyPicker::Hud"] == "") {
		%size = Control::getExtent("playGui");
		Control::setPosition("SkyPicker::Hud", floor((getWord(%size, 0) - $SkyPicker::W) / 2), floor(getWord(%size, 1) * 0.68));
	}
	pushActionMap("skypicker.sae");
	Control::setVisible("SkyPicker::Hud", true);
	SkyPicker::Loop();
}

function SkyPicker::Close() {
	if (!$SkyPicker::KeysPushed)
		return;
	$SkyPicker::KeysPushed = false;
	popActionMap("skypicker.sae");
	Schedule::Cancel("SkyPicker::Loop();");
	Control::setVisible("SkyPicker::Hud", false);
	MarmaladeSkies::Save();
}

function SkyPicker::Toggle() {
	if ($SkyPicker::KeysPushed)
		SkyPicker::Close();
	else if ($MarmaladeSkies::Loaded != "True")
		echo("SkyPicker: MarmaladeSkies.dll is not loaded.");
	else
		SkyPicker::Open();
}

function SkyPicker::onConnected() {
	if (!$SkyPicker::TogglePushed) {
		pushActionMap("skypickerToggle.sae");
		$SkyPicker::TogglePushed = true;
	}
}

function SkyPicker::onLeaveServer() {
	SkyPicker::Close();
	if ($SkyPicker::TogglePushed) {
		popActionMap("skypickerToggle.sae");
		$SkyPicker::TogglePushed = false;
	}
}

function SkyPicker::Wake() {}

function SkyPicker::Init() {
	if ($SkyPicker::Ready)
		return;
	$SkyPicker::Ready = true;
	$SkyPicker::Line = 0;
	Hud::New::Shaded("SkyPicker::Hud", 0, 0, $SkyPicker::W, $SkyPicker::H, SkyPicker::Wake, SkyPicker::Close);
	Control::setVisible("SkyPicker::Hud", false);
	newObject("SkyPicker::Labels", FearGuiFormattedText, 8, 6, 108, $SkyPicker::H - 6);
	newObject("SkyPicker::Values", FearGuiFormattedText, 118, 6, $SkyPicker::W - 122, $SkyPicker::H - 6);
	Hud::Add("SkyPicker::Hud", "SkyPicker::Labels");
	Hud::Add("SkyPicker::Hud", "SkyPicker::Values");

	// Own maps: newActionMap clears an existing map, so never reuse playMap.sae.
	newActionMap("skypickerToggle.sae");
	bindCommand(keyboard0, make, $SkyPicker::KeyMod, $SkyPicker::Key, TO, "SkyPicker::Toggle();");
	newActionMap("skypicker.sae");
	bindCommand(keyboard0, make, "up", TO, "SkyPicker::Move(-1);");
	bindCommand(keyboard0, make, "down", TO, "SkyPicker::Move(1);");
	bindCommand(keyboard0, make, "left", TO, "SkyPicker::Change(-1);");
	bindCommand(keyboard0, make, "right", TO, "SkyPicker::Change(1);");
	Event::Attach(eventConnected, SkyPicker::onConnected);
	Event::Attach(eventLeaveServer, SkyPicker::onLeaveServer);
}

SkyPicker::Init();
