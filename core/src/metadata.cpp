#include "fk/metadata.hpp"

#include "fk/product_info.hpp"

#include <cctype>
#include <chrono>
#include <ctime>
#include <string>

namespace fk {

const char* privacyClassName(PrivacyClass c) {
    switch (c) {
    case PrivacyClass::safe:
        return "safe";
    case PrivacyClass::location:
        return "location";
    case PrivacyClass::identity:
        return "identity";
    case PrivacyClass::unknown:
        return "unknown";
    }
    return "unknown";
}

const char* privacyPresetName(PrivacyPreset p) {
    switch (p) {
    case PrivacyPreset::keep_all_safe:
        return "keep_all_safe";
    case PrivacyPreset::remove_location:
        return "remove_location";
    case PrivacyPreset::remove_identity:
        return "remove_identity";
    }
    return "keep_all_safe";
}

MetadataSet applyPrivacy(const MetadataSet& in, PrivacyPreset p) {
    MetadataSet out = in;
    out.preset = static_cast<int>(p);
    out.hasGps = false; // GPS is never copied (we do not write a GPS IFD in any preset)
    if (p == PrivacyPreset::remove_identity) {
        out.artist.clear();
        out.hostComputer.clear();
    }
    std::vector<MetadataField> kept;
    for (const auto& f : in.fields) {
        if (f.cls == PrivacyClass::location && p != PrivacyPreset::keep_all_safe) continue;
        if (f.cls == PrivacyClass::identity && p == PrivacyPreset::remove_identity) continue;
        kept.push_back(f);
    }
    out.fields = std::move(kept);
    return out;
}

namespace {
std::string xmlEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&':
            o += "&amp;";
            break;
        case '<':
            o += "&lt;";
            break;
        case '>':
            o += "&gt;";
            break;
        case '"':
            o += "&quot;";
            break;
        default:
            o += c;
        }
    }
    return o;
}

std::string extractDc(const std::string& xmp, const std::string& name) {
    // Copies a whole <dc:name>…</dc:name> element if present (title, description, creator, rights).
    const std::string open = "<dc:" + name, close = "</dc:" + name + ">";
    const auto a = xmp.find(open);
    if (a == std::string::npos) return {};
    const auto b = xmp.find(close, a);
    if (b == std::string::npos) return {};
    return xmp.substr(a, b + close.size() - a);
}

/// The value of a property, written as an attribute (qname="value", either quote) or an element
/// (<qname>value</qname>). Searched by hand: std::regex calls itself once per character of a value, and ended
/// the program at one whose closing quote is missing in a damaged file.
std::string findValue(const std::string& xmp, const std::string& qname) {
    constexpr const char* kSpace = " \t\r\n";
    const auto isName = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == ':' || c == '_' || c == '-' || c == '.';
    };
    for (size_t at = xmp.find(qname); at != std::string::npos; at = xmp.find(qname, at + 1)) {
        size_t p = at + qname.size();
        if (at == 0 || isName(xmp[at - 1]) || (p < xmp.size() && isName(xmp[p]))) continue; // another name
        if (xmp[at - 1] == '/') continue;                                                   // </qname>
        if (xmp[at - 1] == '<') {
            p = xmp.find('>', p);
            const size_t end = p == std::string::npos ? p : xmp.find('<', p);
            if (end == std::string::npos || xmp[p - 1] == '/') continue;
            const size_t from = xmp.find_first_not_of(kSpace, p + 1);
            if (from >= end) continue; // empty, or its value is in elements of its own
            return xmp.substr(from, xmp.find_last_not_of(kSpace, end - 1) + 1 - from);
        }
        p = xmp.find_first_not_of(kSpace, p);
        if (p == std::string::npos || xmp[p] != '=') continue;
        p = xmp.find_first_not_of(kSpace, p + 1);
        if (p == std::string::npos || (xmp[p] != '"' && xmp[p] != '\'')) continue;
        const size_t end = xmp.find(xmp[p], p + 1);
        if (end != std::string::npos) return xmp.substr(p + 1, end - p - 1);
    }
    return {};
}
} // namespace

namespace {
/// dc fields copied from the source XMP; the creator is identity and follows the preset (FK-004).
std::vector<const char*> copiedDc(const MetadataSet& m) {
    if (m.preset == static_cast<int>(PrivacyPreset::remove_identity))
        return {"title", "description", "rights"};
    return {"title", "description", "creator", "rights"};
}
} // namespace

std::vector<MetadataField> writtenMetadata(const MetadataSet& m, TagChannel tags) {
    std::vector<MetadataField> out;
    auto add = [&](const char* name, const std::string& v, PrivacyClass c) {
        if (!v.empty()) out.push_back({name, v.size() > 200 ? v.substr(0, 200) : v, c});
    };
    if (tags != TagChannel::none) {
        if (tags == TagChannel::tiff) {
            add("TIFF Make", m.make, PrivacyClass::safe);
            add("TIFF Model", m.model, PrivacyClass::safe);
        }
        add("TIFF Artist", m.artist, PrivacyClass::identity);
        add("TIFF Copyright", m.copyright, PrivacyClass::safe);
        add("TIFF ImageDescription", m.imageDescription, PrivacyClass::safe);
        add("TIFF DocumentName", m.documentName, PrivacyClass::safe);
        add("TIFF HostComputer", m.hostComputer, PrivacyClass::identity);
    }
    if (!m.sourceXmp.empty())
        for (const char* n : copiedDc(m)) {
            std::string v = extractDc(m.sourceXmp, n);
            if (v.empty()) continue;
            // show the text, not the markup
            std::string text;
            bool tag = false;
            for (char c : v) {
                if (c == '<')
                    tag = true;
                else if (c == '>')
                    tag = false;
                else if (!tag && c != '\n')
                    text += c;
            }
            const std::string name = std::string("XMP dc:") + n;
            out.push_back({name, text.substr(0, 200),
                           std::string(n) == "creator" ? PrivacyClass::identity : PrivacyClass::safe});
        }
    return out;
}

std::string buildXmp(const XmpIds& ids, const MetadataSet* source) {
    std::string dc;
    if (source && !source->sourceXmp.empty()) {
        for (const char* n : copiedDc(*source))
            dc += extractDc(source->sourceXmp, n);
    }
    std::string x;
    x += "<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n";
    x += "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n";
    x += " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n";
    x += "  <rdf:Description rdf:about=\"\"\n";
    x += "    xmlns:fk=\"" + std::string(product::kXmpNamespace) + "\"\n";
    x += "    xmlns:xmpMM=\"http://ns.adobe.com/xap/1.0/mm/\"\n";
    x += "    xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n";
    x += "    xmlns:dc=\"http://purl.org/dc/elements/1.1/\"\n";
    x += "    xmp:CreatorTool=\"" + xmlEscape(std::string(product::kName) + " " + product::kVersion) + "\"\n";
    if (!ids.projectId.empty()) x += "    fk:ProjectID=\"" + xmlEscape(ids.projectId) + "\"\n";
    if (!ids.scanId.empty()) x += "    fk:ScanID=\"" + xmlEscape(ids.scanId) + "\"\n";
    if (!ids.itemId.empty()) x += "    fk:ItemID=\"" + xmlEscape(ids.itemId) + "\"\n";
    if (!ids.editVersionId.empty()) {
        x += "    fk:EditVersionID=\"" + xmlEscape(ids.editVersionId) + "\"\n";
        x += "    xmpMM:DocumentID=\"uuid:" + xmlEscape(ids.editVersionId) + "\"\n";
    }
    if (!ids.instanceId.empty()) x += "    xmpMM:InstanceID=\"uuid:" + xmlEscape(ids.instanceId) + "\"\n";
    if (ids.version > 0) x += "    fk:Version=\"" + std::to_string(ids.version) + "\"\n";
    if (!ids.label.empty()) x += "    fk:Label=\"" + xmlEscape(ids.label) + "\"\n";
    if (!ids.frameMode.empty()) x += "    fk:FrameMode=\"" + xmlEscape(ids.frameMode) + "\"\n";
    if (!dc.empty()) {
        x += "  >\n" + dc + "\n  </rdf:Description>\n";
    } else {
        x += "  />\n";
    }
    x += " </rdf:RDF>\n</x:xmpmeta>\n";
    x += std::string(2048, ' ') + "\n"; // padding for in-place editing by other tools
    x += "<?xpacket end=\"w\"?>";
    return x;
}

XmpIds parseXmpIds(const std::string& xmp) {
    XmpIds ids;
    ids.projectId = findValue(xmp, "fk:ProjectID");
    ids.scanId = findValue(xmp, "fk:ScanID");
    ids.itemId = findValue(xmp, "fk:ItemID");
    ids.editVersionId = findValue(xmp, "fk:EditVersionID");
    if (ids.editVersionId.empty()) {
        std::string doc = findValue(xmp, "xmpMM:DocumentID");
        if (doc.rfind("uuid:", 0) == 0) ids.editVersionId = doc.substr(5);
    }
    const std::string v = findValue(xmp, "fk:Version");
    if (!v.empty()) {
        try {
            ids.version = std::stoi(v);
        } catch (...) {
            ids.version = 0;
        }
    }
    ids.label = findValue(xmp, "fk:Label");
    ids.frameMode = findValue(xmp, "fk:FrameMode");
    return ids;
}

std::string tiffDateTimeNow() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y:%m:%d %H:%M:%S", &tm);
    return buf;
}

std::string isoDateTimeNowUtc() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

} // namespace fk
