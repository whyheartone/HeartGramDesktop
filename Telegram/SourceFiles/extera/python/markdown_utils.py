"""HeartGram Android SDK compatibility, ported from TMessagesProj/src/main/python/markdown_utils.py."""

from typing import Any, List, Optional

from extera_utils.text_formatting import RawEntity, TLEntityType, parse_raw

__all__ = [
    "MarkdownEntity",
    "ParsedText",
    "ParsedMessage",
    "RawEntity",
    "TLEntityType",
    "parse_markdown",
    "parse_html",
    "to_utf16_len",
    "count_chars_until",
]


def to_utf16_len(s: str) -> int:
    return len(s.encode("utf-16-le", errors="surrogatepass")) // 2


def count_chars_until(string: str, stop_chars: str, start_index: int = 0) -> int:
    for offset, ch in enumerate(string[start_index:]):
        if ch in stop_chars:
            return offset
    return len(string[start_index:])


class MarkdownEntity:
    """One formatting span, materialised into TLRPC only on demand.

    Attributes mirror TLRPC.MessageEntity so that plugins can read
    ``entity.offset`` / ``entity.length`` before conversion.
    """

    __slots__ = ("offset", "length", "type", "url", "language",
                 "document_id", "collapsed", "_raw")

    def __init__(self, raw: RawEntity):
        self._raw = raw
        self.offset = raw.offset
        self.length = raw.length
        self.type = raw.type
        self.url = raw.url
        self.language = raw.language
        self.document_id = raw.document_id
        self.collapsed = raw.collapsed

    def to_tlrpc_object(self) -> Any:
        """Build the matching ``TLRPC.TL_messageEntity*`` instance.

        Reads the live attributes rather than the captured RawEntity, so a
        plugin that shifts ``entity.offset`` (common when prepending a header
        to the message) gets the shift honoured.
        """
        from extera_utils.text_formatting import _materialize_entities

        raw = RawEntity(
            offset=int(self.offset),
            length=int(self.length),
            type=self.type,
            url=self.url,
            language=self.language,
            document_id=self.document_id,
            collapsed=bool(self.collapsed),
        )
        return _materialize_entities([raw])[0]

    def __repr__(self) -> str:
        return (f"MarkdownEntity({self.type}, offset={self.offset}, "
                f"length={self.length})")


class ParsedText:
    """Result of :func:`parse_markdown`: plain ``text`` plus ``entities``."""

    __slots__ = ("text", "entities")

    def __init__(self, text: str, entities: List[MarkdownEntity]):
        self.text = text
        self.entities = entities

    # Some plugins unpack the result instead of using the attributes.
    def __iter__(self):
        return iter((self.text, self.entities))

    def __len__(self) -> int:
        return len(self.text)

    def __str__(self) -> str:
        return self.text

    def __repr__(self) -> str:
        return f"ParsedText({self.text!r}, {len(self.entities)} entities)"


ParsedMessage = ParsedText


def _parse(text: Any, parse_mode: str) -> ParsedText:
    plain, raw_entities = parse_raw("" if text is None else str(text), parse_mode)
    return ParsedText(plain, [MarkdownEntity(raw) for raw in raw_entities])


def parse_markdown(text: Any) -> ParsedText:
    """Parse Telegram-flavoured Markdown into plain text plus entities."""
    return _parse(text, "Markdown")


def parse_html(text: Any) -> ParsedText:
    """HTML counterpart of :func:`parse_markdown`, same result shape."""
    return _parse(text, "HTML")
