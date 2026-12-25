"""Microphone and speaker mute and speaker volume, read from and written to the real endpoints."""

import json
import logging
import os
import sys
import warnings
from collections.abc import Callable, Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Protocol

# Endpoint callbacks need the multithreaded apartment, chosen before comtypes loads.
sys.coinit_flags = 0  # type: ignore[attr-defined]

from _ctypes import COMError  # noqa: E402

import comtypes  # noqa: E402
from pycaw.callbacks import AudioEndpointVolumeCallback, MMNotificationClient  # noqa: E402
from pycaw.constants import CLSID_MMDeviceEnumerator  # noqa: E402
from pycaw.pycaw import AudioUtilities, IAudioEndpointVolume, IMMDeviceEnumerator  # noqa: E402

log = logging.getLogger("deskdeck.audio")

_RENDER, _CAPTURE, _CONSOLE, _COMMUNICATIONS, _ACTIVE = 0, 1, 0, 2, 1


class Endpoint(Protocol):
    @property
    def id(self) -> str: ...
    @property
    def name(self) -> str: ...
    @property
    def flow(self) -> str:
        """Either "capture" or "render"."""
        ...

    def get_mute(self) -> bool: ...
    def set_mute(self, muted: bool) -> None: ...
    def get_volume(self) -> float:
        """Master volume, 0 to 1."""
        ...

    def set_volume(self, level: float) -> None: ...


class Backend(Protocol):
    def endpoints(self) -> Sequence[Endpoint]:
        """All active endpoints."""
        ...

    def default_capture_id(self) -> str | None: ...

    def call_capture_id(self) -> str | None:
        """The microphone that calls use, when Windows has another one for them."""
        ...

    def default_render_id(self) -> str | None: ...


@dataclass(frozen=True)
class AudioState:
    mic: bool | None
    all: bool | None
    vol: int | None = None  # default speaker, percent


def _read(endpoint: Endpoint) -> bool | None:
    try:
        return endpoint.get_mute()
    except Exception as error:
        log.warning("mute read failed: %s", type(error).__name__)
        return None


def _write(endpoint: Endpoint, muted: bool) -> bool:
    try:
        endpoint.set_mute(muted)
        return True
    except Exception as error:
        log.warning("mute change failed: %s", type(error).__name__)
        return False


class AudioController:
    """Toggles mutes and remembers what "mute everything" changed.

    The saved file maps endpoint id to its mute state from before. An entry is
    kept only while that endpoint is still muted. "active" is false once the
    user has undone the mute, leaving entries for devices that were unplugged.
    """

    def __init__(self, backend: Backend, state_path: Path) -> None:
        self._backend = backend
        self._path = state_path
        self._active = False
        self._prior: dict[str, bool] = {}
        self._load()

    def state(self) -> AudioState:
        endpoints = self._backend.endpoints()
        mics = [_read(e) for e in self._mics(endpoints)]
        mic = None if not mics or None in mics else all(mics)
        mutes = [_read(e) for e in self._targets(endpoints)]
        everything: bool | None = None
        if False in mutes:
            everything = False
        elif mutes and None not in mutes:
            everything = True
        return AudioState(mic, everything, self._volume(endpoints))

    def set_volume(self, percent: int) -> None:
        """Move the default speaker's volume. Its mute is left as it is."""
        speaker = self._speaker(self._backend.endpoints())
        if speaker is None:
            return
        try:
            speaker.set_volume(min(100, max(0, percent)) / 100)
        except Exception as error:
            log.warning("volume change failed: %s", type(error).__name__)

    def _speaker(self, endpoints: Sequence[Endpoint]) -> Endpoint | None:
        default = self._backend.default_render_id()
        return next((e for e in endpoints if e.id == default and e.flow == "render"), None)

    def _volume(self, endpoints: Sequence[Endpoint]) -> int | None:
        speaker = self._speaker(endpoints)
        if speaker is None:
            return None
        try:
            return round(speaker.get_volume() * 100)
        except Exception as error:
            log.warning("volume read failed: %s", type(error).__name__)
            return None

    def toggle_mic(self) -> None:
        mics = self._mics(self._backend.endpoints())
        mutes = [_read(e) for e in mics]
        muted = all(
            m for m in mutes if m is not None
        )  # one that is still live is muted along with the rest
        for endpoint, now in zip(mics, mutes, strict=True):
            if now is not None:
                _write(endpoint, not muted)

    def _mics(self, endpoints: Sequence[Endpoint]) -> list[Endpoint]:
        used = {self._backend.default_capture_id(), self._backend.call_capture_id()}
        return [e for e in endpoints if e.id in used]

    def toggle_all(self) -> None:
        targets = self._targets(self._backend.endpoints())
        current = [(e, m) for e in targets if (m := _read(e)) is not None]
        if not current:
            return
        if all(muted for _, muted in current):
            self._unmute([e for e, _ in current])
        else:
            self._mute(current)

    def sync(self) -> None:
        """Call after any audio change."""
        if not self._prior:
            return
        changed = undone = False
        endpoints = self._backend.endpoints()
        for endpoint in endpoints:
            if endpoint.id not in self._prior:
                continue
            muted = _read(endpoint)
            if muted is None:
                continue
            # Unmuted elsewhere: no longer ours. Muted but already undone: a
            # device that was unplugged at the time has come back.
            if muted and (self._active or not _write(endpoint, self._prior[endpoint.id])):
                continue
            undone |= self._active and not muted and not self._prior[endpoint.id]
            del self._prior[endpoint.id]
            changed = True
        # Undone by hand: nothing we muted here is still muted, so a device that
        # was unplugged must be restored when it returns.
        if undone and not any(self._prior.get(e.id) is False for e in endpoints):
            self._active = False
        # Entries that only say "was already muted" leave nothing to restore.
        if all(self._prior.values()):
            changed |= bool(self._prior)
            self._prior.clear()
        if changed:
            self._save()

    def _mute(self, current: list[tuple[Endpoint, bool]]) -> None:
        for endpoint, muted in current:
            self._prior[endpoint.id] = self._prior.get(endpoint.id, True) if muted else False
        self._active = True
        self._save()
        for endpoint, muted in current:
            if not muted:
                _write(endpoint, True)

    def _unmute(self, endpoints: list[Endpoint]) -> None:
        saved = self._active and any(e.id in self._prior for e in endpoints)
        for endpoint in endpoints:
            if not saved:
                _write(endpoint, False)
            elif endpoint.id in self._prior and _write(endpoint, self._prior[endpoint.id]):
                del self._prior[endpoint.id]
        self._active = False
        self._save()

    @staticmethod
    def _targets(endpoints: Sequence[Endpoint]) -> list[Endpoint]:
        return [e for e in endpoints if not (e.flow == "capture" and "loopback" in e.name.lower())]

    def _load(self) -> None:
        try:
            data = json.loads(self._path.read_text(encoding="utf-8"))
            prior = {str(key): bool(value) for key, value in data["prior"].items()}
            self._active, self._prior = bool(data["active"]), prior
        except FileNotFoundError:
            pass
        except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
            log.warning("saved mute state unreadable: %s", type(error).__name__)

    def _save(self) -> None:
        # A failed save must not stop a mute, so it is only logged.
        try:
            if not self._prior:
                self._path.unlink(missing_ok=True)
                return
            self._path.parent.mkdir(parents=True, exist_ok=True)
            temporary = self._path.with_suffix(".tmp")
            temporary.write_text(
                json.dumps({"active": self._active, "prior": self._prior}), encoding="utf-8"
            )
            os.replace(temporary, self._path)
        except OSError as error:
            log.error("cannot save mute state: %s", type(error).__name__)


@dataclass(frozen=True)
class CoreEndpoint:
    id: str
    name: str
    flow: str
    volume: Any

    def get_mute(self) -> bool:
        return bool(self.volume.GetMute())

    def set_mute(self, muted: bool) -> None:
        self.volume.SetMute(muted, None)

    def get_volume(self) -> float:
        return float(self.volume.GetMasterVolumeLevelScalar())

    def set_volume(self, level: float) -> None:
        self.volume.SetMasterVolumeLevelScalar(level, None)


class _VolumeWatch(AudioEndpointVolumeCallback):  # type: ignore[misc]
    def __init__(self, notify: Callable[[str], None]) -> None:
        super().__init__()
        self._notify = notify

    def on_notify(self, *_: object) -> None:
        self._notify("audio")


class _DeviceWatch(MMNotificationClient):  # type: ignore[misc]
    def __init__(self, notify: Callable[[str], None]) -> None:
        super().__init__()
        self._notify = notify

    def on_default_device_changed(self, *_: object) -> None:
        self._notify("devices")

    def on_device_added(self, *_: object) -> None:
        self._notify("devices")

    def on_device_removed(self, *_: object) -> None:
        self._notify("devices")

    def on_device_state_changed(self, *_: object) -> None:
        self._notify("devices")


class CoreAudio:
    """Windows Core Audio. Callbacks arrive on COM threads and only call notify."""

    def __init__(self) -> None:
        self._enumerator = comtypes.CoCreateInstance(
            CLSID_MMDeviceEnumerator, IMMDeviceEnumerator, comtypes.CLSCTX_INPROC_SERVER
        )
        self._names: dict[str, str] = {}
        self._notify: Callable[[str], None] | None = None
        self._device_watch: _DeviceWatch | None = None
        self._volume_watches: list[tuple[Any, _VolumeWatch]] = []

    def endpoints(self) -> list[CoreEndpoint]:
        found = []
        for flow, name in ((_CAPTURE, "capture"), (_RENDER, "render")):
            collection = self._enumerator.EnumAudioEndpoints(flow, _ACTIVE)
            for index in range(collection.GetCount()):
                try:
                    device = collection.Item(index)
                    key = device.GetId()
                    raw = device.Activate(IAudioEndpointVolume._iid_, comtypes.CLSCTX_ALL, None)
                    # Not ctypes.cast, which would release the object twice.
                    volume = raw.QueryInterface(IAudioEndpointVolume)
                    found.append(CoreEndpoint(key, self._name(key, device), name, volume))
                except Exception as error:
                    log.warning("endpoint skipped: %s", type(error).__name__)
        return found

    def default_capture_id(self) -> str | None:
        return self._default_id(_CAPTURE)

    def call_capture_id(self) -> str | None:
        return self._default_id(_CAPTURE, _COMMUNICATIONS)

    def default_render_id(self) -> str | None:
        return self._default_id(_RENDER)

    def _default_id(self, flow: int, role: int = _CONSOLE) -> str | None:
        try:
            return str(self._enumerator.GetDefaultAudioEndpoint(flow, role).GetId())
        except COMError:
            return None

    def watch(self, notify: Callable[[str], None]) -> None:
        """Start reporting "audio" (a mute or volume moved) and "devices"."""
        self._notify = notify
        self._device_watch = _DeviceWatch(notify)
        self._enumerator.RegisterEndpointNotificationCallback(self._device_watch)
        self.rewatch()

    def rewatch(self) -> None:
        """Follow the current set of endpoints. Not to be called from a callback."""
        if self._notify is None:
            return
        endpoints = self.endpoints()  # first, so that a failure keeps the old watches
        self._drop_volume_watches()
        for endpoint in endpoints:
            watch = _VolumeWatch(self._notify)
            try:
                endpoint.volume.RegisterControlChangeNotify(watch)
                self._volume_watches.append((endpoint.volume, watch))
            except COMError:
                log.warning("cannot watch an endpoint")

    def close(self) -> None:
        self._drop_volume_watches()
        if self._device_watch is not None:
            self._enumerator.UnregisterEndpointNotificationCallback(self._device_watch)
            self._device_watch = None
        self._notify = None

    def _drop_volume_watches(self) -> None:
        for volume, watch in self._volume_watches:
            try:
                volume.UnregisterControlChangeNotify(watch)
            except COMError:
                pass  # The endpoint has gone, and its registration with it.
        self._volume_watches.clear()

    def _name(self, key: str, device: Any) -> str:
        if key not in self._names:
            with warnings.catch_warnings():
                warnings.simplefilter("ignore")
                self._names[key] = AudioUtilities.CreateDevice(device).FriendlyName or ""
        return self._names[key]
