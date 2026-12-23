"""A stand-in for Spotify's Soloist, for tests. Contains nothing of Spotify's."""

from .soloist import Behaviour, SimulatedSoloist
from .sound import PulseSound, SilentClock

__all__ = ["Behaviour", "PulseSound", "SilentClock", "SimulatedSoloist"]
