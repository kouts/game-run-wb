"""Read the current product identity for fixture staging."""
import re


def product_identity(config):
    values = dict(re.findall(
        r"^\s*(APP_DISPLAY_NAME|APP_FILE_STEM)\s*:=\s*([^\r\n#]+)",
        config.read_text(encoding="ascii"), re.MULTILINE,
    ))
    name = values.get("APP_DISPLAY_NAME", "").strip()
    stem = values.get("APP_FILE_STEM", "").strip()
    if not name or not name.isprintable() or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", stem):
        raise ValueError(f"Invalid product identity in {config}")
    return name, stem
