#include "extera/extera_runtime.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>

#include <algorithm>

#include <zlib.h>

namespace Extera::Runtime {
namespace {

constexpr auto kEndSignature = quint32(0x06054b50);
constexpr auto kCentralSignature = quint32(0x02014b50);
constexpr auto kLocalSignature = quint32(0x04034b50);
// Limit allocations even if the embedded directory has been truncated or damaged.
constexpr auto kMaxEntrySize = 128 * 1024 * 1024;
constexpr auto kSignatureFile = "python/.runtime_sig";

[[nodiscard]] quint16 U16(const QByteArray &data, int offset) {
	const auto bytes = reinterpret_cast<const uchar*>(data.constData());
	return quint16(bytes[offset]) | (quint16(bytes[offset + 1]) << 8);
}

[[nodiscard]] quint32 U32(const QByteArray &data, int offset) {
	return quint32(U16(data, offset))
		| (quint32(U16(data, offset + 2)) << 16);
}

struct Archive {
	QFile file;
	qint64 start = 0;
	QByteArray directory;
	int count = 0;
	QByteArray signature;
};

// The zip is appended to the exe; offsets inside it are relative to its own
// start, so the start is recovered from where the end record points.
[[nodiscard]] bool Open(Archive &archive) {
	archive.file.setFileName(QCoreApplication::applicationFilePath());
	if (!archive.file.open(QIODevice::ReadOnly)) {
		return false;
	}
	const auto size = archive.file.size();
	const auto tailSize = std::min<qint64>(size, 65557);
	if (!archive.file.seek(size - tailSize)) {
		return false;
	}
	const auto tail = archive.file.read(tailSize);
	for (auto i = int(tail.size()) - 22; i >= 0; --i) {
		if (U32(tail, i) != kEndSignature) {
			continue;
		}
		const auto comment = int(U16(tail, i + 20));
		if (i + 22 + comment != tail.size()) {
			continue;
		}
		archive.count = int(U16(tail, i + 10));
		const auto directorySize = qint64(U32(tail, i + 12));
		const auto directoryOffset = qint64(U32(tail, i + 16));
		const auto directoryAbsolute = (size - tailSize) + i - directorySize;
		archive.start = directoryAbsolute - directoryOffset;
		if (archive.start < 0 || archive.count <= 0
				|| directorySize < 46 * archive.count
				|| directorySize > 8 * 1024 * 1024) {
			return false;
		}
		if (!archive.file.seek(directoryAbsolute)) {
			return false;
		}
		archive.directory = archive.file.read(directorySize);
		// Directory entries already contain file sizes, names and CRCs.
		// Relinking the client alone must not reinstall the same runtime.
		archive.signature = QCryptographicHash::hash(
			archive.directory, QCryptographicHash::Sha256).toHex();
		return archive.directory.size() == directorySize;
	}
	return false;
}

[[nodiscard]] bool Inflate(
		const QByteArray &packed,
		QByteArray &result,
		qint64 size) {
	result.resize(int(size));
	auto stream = z_stream();
	stream.next_in = reinterpret_cast<Bytef*>(
		const_cast<char*>(packed.constData()));
	stream.avail_in = uInt(packed.size());
	stream.next_out = reinterpret_cast<Bytef*>(result.data());
	stream.avail_out = uInt(result.size());
	if (inflateInit2(&stream, -15) != Z_OK) {
		return false;
	}
	const auto code = inflate(&stream, Z_FINISH);
	inflateEnd(&stream);
	return (code == Z_STREAM_END)
		&& (stream.total_in == packed.size())
		&& (stream.total_out == size_t(size));
}

[[nodiscard]] bool SafeRelative(const QString &name) {
	return (name.startsWith(u"python/") || name.startsWith(u"modules/"))
		&& !name.contains(u"/../")
		&& !name.endsWith(u"/..")
		&& !name.contains(u'\\')
		&& !name.contains(QChar::Null)
		&& !name.contains(u':')
		&& QDir::cleanPath(name) == name;
}

[[nodiscard]] bool Save(const QString &path, const QByteArray &data) {
	auto out = QSaveFile(path);
	return out.open(QIODevice::WriteOnly)
		&& out.write(data) == data.size()
		&& out.commit();
}

[[nodiscard]] quint32 Checksum(const QByteArray &bytes) {
	return crc32(0, reinterpret_cast<const Bytef*>(bytes.constData()),
		uInt(bytes.size()));
}

[[nodiscard]] bool Extract(Archive &archive, const QString &root, bool current) {
	auto offset = 0;
	for (auto i = 0; i != archive.count; ++i) {
		if (offset + 46 > archive.directory.size()
			|| U32(archive.directory, offset) != kCentralSignature) {
			return false;
		}
		const auto method = int(U16(archive.directory, offset + 10));
		const auto crc = U32(archive.directory, offset + 16);
		const auto compressed = qint64(U32(archive.directory, offset + 20));
		const auto size = qint64(U32(archive.directory, offset + 24));
		const auto nameLength = int(U16(archive.directory, offset + 28));
		const auto extraLength = int(U16(archive.directory, offset + 30));
		const auto commentLength = int(U16(archive.directory, offset + 32));
		const auto localOffset = qint64(U32(archive.directory, offset + 42));
		const auto nameOffset = offset + 46;
		offset += 46 + nameLength + extraLength + commentLength;
		if (offset > archive.directory.size()
				|| compressed > kMaxEntrySize || size > kMaxEntrySize
				|| (method != 0 && method != 8)) {
			return false;
		}
		const auto rawName = QByteArrayView(archive.directory).sliced(
			nameOffset, nameLength);
		// On a warm start only stat the bootstrap files and optional helpers.
		if (current && rawName != "python/python.exe"
				&& rawName != "python/python311.dll"
				&& rawName != "python/python311.zip"
				&& !rawName.startsWith("python/extera/")
				&& !rawName.startsWith("modules/")) {
			continue;
		}
		const auto name = QString::fromUtf8(rawName);
		if (!SafeRelative(name)) {
			return false;
		}
		const auto path = root + name;
		// Reuse unchanged files, in particular DLLs loaded by another instance.
		const auto info = QFileInfo(path);
		if (info.isFile() && info.size() == size) {
			auto existing = QFile(path);
			if (current || (existing.open(QIODevice::ReadOnly)
					&& Checksum(existing.readAll()) == crc)) {
				continue;
			}
		}
		if (!archive.file.seek(archive.start + localOffset)) {
			return false;
		}
		const auto header = archive.file.read(30);
		if (header.size() != 30 || U32(header, 0) != kLocalSignature) {
			return false;
		}
		const auto skip = int(U16(header, 26)) + int(U16(header, 28));
		const auto start = archive.start + localOffset + 30 + skip;
		if (start + compressed > archive.file.size() || !archive.file.seek(start)) {
			return false;
		}
		const auto packed = archive.file.read(compressed);
		if (packed.size() != compressed) {
			return false;
		}
		auto data = QByteArray();
		if (method == 0) {
			data = packed;
		} else if (method != 8 || !Inflate(packed, data, size)) {
			return false;
		}
		if (data.size() != size || Checksum(data) != crc
				|| !QDir().mkpath(QFileInfo(path).absolutePath())
				|| !Save(path, data)) {
			return false;
		}
	}
	return true;
}

} // namespace

bool Ensure() {
	auto archive = Archive();
	if (!Open(archive)) {
		// Unbundled development builds use a runtime next to the executable.
		return archive.count == 0;
	}
	const auto root = QCoreApplication::applicationDirPath() + '/';
	auto marker = QFile(root + QString::fromLatin1(kSignatureFile));
	const auto current = marker.open(QIODevice::ReadOnly)
		&& marker.read(archive.signature.size() + 1) == archive.signature
		&& (!archive.directory.contains("python/Lib/site-packages/")
			|| QDir(root + u"python/Lib/site-packages").exists());
	marker.close();
	if (!current && marker.exists() && !marker.remove()) {
		return false;
	}
	if (!Extract(archive, root, current)) {
		return false;
	}
	if (!current) {
		(void)Save(marker.fileName(), archive.signature);
	}
	return true;
}

} // namespace Extera::Runtime
