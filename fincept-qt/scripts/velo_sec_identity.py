"""Operator identity for the User-Agent sent to SEC EDGAR."""
import os
import re
from typing import Optional


class SecIdentityError(ValueError):
    """A contact address must be configured before sending a request to the SEC."""


def resolve_sec_identity(identity: Optional[str] = None) -> str:
    """Use a supplied EDGAR identity or the operator's configured Velo contact."""
    value = (identity or "").strip() or os.environ.get("EDGAR_IDENTITY", "").strip()
    if not value:
        contact = os.environ.get("VELO_DATA_CONTACT", "").strip()
        if contact:
            value = "VeloTerminal " + contact
    if not value or not re.search(r"[^\s<>@]+@[^\s<>@]+", value) or any(
            ord(ch) < 32 or ord(ch) == 127 for ch in value):
        raise SecIdentityError(
            "SEC requests need a contact email. Set EDGAR_IDENTITY to your name or "
            "organization and email address, or set VELO_DATA_CONTACT to your email address."
        )
    return value
