class DunnockError(Exception):
    """Base class of every error this package raises."""


class InvalidInputError(DunnockError, ValueError):
    """A part, sheet or setting is outside what the engine accepts."""


class EngineError(DunnockError, RuntimeError):
    """The native engine could not be loaded, or failed on an input it accepted."""
