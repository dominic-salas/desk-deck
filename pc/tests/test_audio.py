from pathlib import Path

from audio import AudioController, AudioState


class Endpoint:
    def __init__(self, id: str, flow: str, muted: bool = False, name: str = "") -> None:
        self.id, self.flow, self.muted, self.name = id, flow, muted, name or id
        self.fail = False
        self.volume = 0.5
        self.volume_writes: list[float] = []

    def get_mute(self) -> bool:
        if self.fail:
            raise OSError("device gone")
        return self.muted

    def set_mute(self, muted: bool) -> None:
        if self.fail:
            raise OSError("device gone")
        self.muted = muted

    def get_volume(self) -> float:
        if self.fail:
            raise OSError("device gone")
        return self.volume

    def set_volume(self, level: float) -> None:
        if self.fail:
            raise OSError("device gone")
        self.volume = level
        self.volume_writes.append(level)


class Backend:
    def __init__(self, *endpoints: Endpoint) -> None:
        self.devices = list(endpoints)
        self.default = next((e.id for e in endpoints if e.flow == "capture"), None)
        self.calls = self.default
        self.speaker = next((e.id for e in endpoints if e.flow == "render"), None)

    def endpoints(self) -> list[Endpoint]:
        return list(self.devices)

    def default_capture_id(self) -> str | None:
        return self.default

    def call_capture_id(self) -> str | None:
        return self.calls

    def default_render_id(self) -> str | None:
        return self.speaker


def rig() -> tuple[Backend, dict[str, Endpoint]]:
    devices = [
        Endpoint("mic", "capture"),
        Endpoint("cam", "capture", muted=True),
        Endpoint("loop", "capture", name="Speakers (Loopback)"),
        Endpoint("spk", "render"),
        Endpoint("hdmi", "render", muted=True),
    ]
    return Backend(*devices), {d.id: d for d in devices}


def mutes(d: dict[str, Endpoint]) -> dict[str, bool]:
    return {key: e.muted for key, e in d.items()}


def test_state_comes_from_endpoints(tmp_path: Path) -> None:
    backend, d = rig()
    control = AudioController(backend, tmp_path / "s.json")
    assert control.state() == AudioState(mic=False, all=False, vol=50)
    for key in ("mic", "spk"):
        d[key].muted = True
    assert control.state() == AudioState(mic=True, all=True, vol=50)


def test_state_is_unknown_without_devices_or_readings(tmp_path: Path) -> None:
    assert AudioController(Backend(), tmp_path / "s.json").state() == AudioState(None, None)
    broken = Endpoint("mic", "capture")
    broken.fail = True
    assert AudioController(Backend(broken), tmp_path / "s.json").state() == AudioState(None, None)


def test_toggle_mic_flips_only_the_default_capture(tmp_path: Path) -> None:
    backend, d = rig()
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_mic()
    assert d["mic"].muted and not d["spk"].muted
    backend.default = backend.calls = "cam"
    control.toggle_mic()
    assert not d["cam"].muted and d["mic"].muted
    backend.default = None
    control.toggle_mic()


def test_toggle_all_restores_exactly_and_skips_loopback(tmp_path: Path) -> None:
    backend, d = rig()
    before = mutes(d)
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_all()
    assert mutes(d) == {"mic": True, "cam": True, "loop": False, "spk": True, "hdmi": True}
    control.sync()
    control.toggle_all()
    assert mutes(d) == before
    assert not (tmp_path / "s.json").exists()


def test_saved_state_survives_a_restart(tmp_path: Path) -> None:
    backend, d = rig()
    before = mutes(d)
    AudioController(backend, tmp_path / "x" / "s.json").toggle_all()
    AudioController(backend, tmp_path / "x" / "s.json").toggle_all()
    assert mutes(d) == before


def test_saved_state_is_written_before_anything_is_muted(tmp_path: Path) -> None:
    path = tmp_path / "s.json"
    seen: list[bool] = []

    class Spy(Endpoint):
        def set_mute(self, muted: bool) -> None:
            seen.append(path.exists())
            super().set_mute(muted)

    AudioController(Backend(Spy("mic", "capture")), path).toggle_all()
    assert seen == [True]


def test_corrupt_save_file_unmutes_everything(tmp_path: Path) -> None:
    backend, d = rig()
    path = tmp_path / "s.json"
    path.write_text("{not json", encoding="utf-8")
    for e in d.values():
        e.muted = True
    AudioController(backend, path).toggle_all()
    assert mutes(d) == {"mic": False, "cam": False, "loop": True, "spk": False, "hdmi": False}


def test_pressing_again_after_a_partial_unmute_keeps_the_original_state(tmp_path: Path) -> None:
    backend, d = rig()
    before = mutes(d)
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_all()
    d["spk"].muted = False
    control.sync()
    control.toggle_all()
    assert d["spk"].muted
    control.toggle_all()
    assert mutes(d) == before


def test_mute_made_by_hand_after_unmuting_elsewhere_is_kept(tmp_path: Path) -> None:
    backend, d = rig()
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_all()
    for key in ("mic", "cam", "spk", "hdmi"):
        d[key].muted = False
    control.sync()
    d["spk"].muted = True
    control.toggle_all()
    control.toggle_all()
    assert mutes(d) == {"mic": False, "cam": False, "loop": False, "spk": True, "hdmi": False}


def test_unplugged_device_is_restored_when_it_returns(tmp_path: Path) -> None:
    backend, d = rig()
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_all()
    backend.devices.remove(d["spk"])
    control.sync()
    control.toggle_all()
    assert d["spk"].muted
    backend.devices.append(d["spk"])
    control.sync()
    assert not d["spk"].muted
    assert not (tmp_path / "s.json").exists()


def test_new_device_is_included_and_restored(tmp_path: Path) -> None:
    backend, d = rig()
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_all()
    usb = Endpoint("usb", "render")
    backend.devices.append(usb)
    assert control.state().all is False
    control.toggle_all()
    assert usb.muted
    control.toggle_all()
    assert not usb.muted and not d["spk"].muted and d["hdmi"].muted


def test_a_failing_device_does_not_stop_the_others(tmp_path: Path) -> None:
    backend, d = rig()
    d["spk"].fail = True
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_all()
    assert d["mic"].muted and d["hdmi"].muted
    control.toggle_all()
    assert not d["mic"].muted


def test_unmute_works_when_only_previously_muted_entries_are_left(tmp_path: Path) -> None:
    mic, spk = Endpoint("mic", "capture", muted=True), Endpoint("spk", "render")
    control = AudioController(Backend(mic, spk), tmp_path / "s.json")
    control.toggle_all()
    spk.muted = False
    control.sync()
    spk.muted = True
    control.sync()
    control.toggle_all()
    assert not spk.muted and not mic.muted


def test_undoing_elsewhere_still_restores_an_unplugged_device(tmp_path: Path) -> None:
    spk, usb = Endpoint("spk", "render"), Endpoint("usb", "render")
    backend = Backend(spk, usb)
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_all()
    backend.devices.remove(usb)
    spk.muted = False
    control.sync()
    backend.devices.append(usb)
    control.sync()
    assert not usb.muted


def test_volume_is_the_default_speaker_in_percent(tmp_path: Path) -> None:
    backend, d = rig()
    control = AudioController(backend, tmp_path / "s.json")
    d["spk"].volume = 0.6399999
    d["hdmi"].volume = 0.1
    assert control.state().vol == 64
    d["spk"].fail = True
    assert control.state().vol is None
    backend.speaker = None
    assert control.state().vol is None


def test_setting_the_volume_moves_only_the_speaker_and_never_a_mute(tmp_path: Path) -> None:
    backend, d = rig()
    control = AudioController(backend, tmp_path / "s.json")
    d["spk"].muted = True
    before = mutes(d)
    control.set_volume(70)
    control.set_volume(250)
    control.set_volume(-3)
    assert d["spk"].volume_writes == [0.7, 1.0, 0.0]
    assert not d["hdmi"].volume_writes and not d["mic"].volume_writes
    assert mutes(d) == before
    d["spk"].fail = True
    control.set_volume(10)  # a device that has gone is not an error


def test_a_second_microphone_for_calls_is_muted_too(tmp_path: Path) -> None:
    backend, d = rig()
    backend.calls = "cam"
    d["cam"].muted = False
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_mic()
    assert d["mic"].muted and d["cam"].muted
    assert control.state().mic is True
    d["cam"].muted = False  # one is live again: that is not muted
    assert control.state().mic is False
    control.toggle_mic()
    assert d["mic"].muted and d["cam"].muted
    control.toggle_mic()
    assert not d["mic"].muted and not d["cam"].muted


def test_a_call_microphone_that_cannot_be_read_does_not_block_the_other(tmp_path: Path) -> None:
    backend, d = rig()
    backend.calls = "cam"
    d["cam"].fail = True
    control = AudioController(backend, tmp_path / "s.json")
    control.toggle_mic()
    assert d["mic"].muted
    control.toggle_mic()
    assert not d["mic"].muted
