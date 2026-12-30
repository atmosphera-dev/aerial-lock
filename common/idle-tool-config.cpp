#include "idle-tool-config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <cmath>
#include <limits>

namespace Aerial {
namespace {
constexpr qint64 fileLimit = 1024 * 1024;
constexpr int includeLimit = 8;
constexpr int filesLimit = 64;

// No evaluation, process execution, or script inspection at this boundary.
std::optional<QByteArray> readFile(const QString &path)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > fileLimit) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    auto bytes = file.read(fileLimit + 1);
    if (bytes.size() > fileLimit || file.error() != QFile::NoError) return {};
    return bytes;
}

int secondsValue(const QString &text)
{
    bool ok = false;
    const auto value = text.toDouble(&ok);
    return ok && std::isfinite(value) && value > 0 && value <= std::numeric_limits<int>::max()
        ? int(std::ceil(value)) : 0;
}

int jsonSeconds(const QJsonValue &value)
{
    return value.isDouble() ? secondsValue(QString::number(value.toDouble(), 'g', 17)) : 0;
}
bool validField(const QJsonObject &object, const QString &key, QJsonValue::Type type)
{
    return !object.contains(key) || object.value(key).type() == type;
}
int earlier(int a, int b) { return a > 0 && b > 0 ? std::min(a, b) : std::max(a, b); }

QString uncomment(const QString &line)
{
    QChar quote;
    bool escaped = false;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const auto c = line[i];
        if (escaped) { escaped = false; continue; }
        if (c == '\\' && quote != '\'') { escaped = true; continue; }
        if (!quote.isNull()) { if (c == quote) quote = {}; }
        else if (c == '\'' || c == '"') quote = c;
        else if (c == '#') return line.left(i).trimmed();
    }
    return line.trimmed();
}

// A deliberately non-executing shell lexer. Preserve command operands inside
// quotes, including swaymsg's quoted output action and sh -c's command string.
std::optional<QStringList> words(const QString &text, bool configLine = false)
{
    QStringList result;
    QString word;
    QChar quote;
    bool escaped = false, started = false;
    for (const auto c : text) {
        if (escaped) { word += c; escaped = false; started = true; continue; }
        if (c == '\\' && quote != '\'') { escaped = true; continue; }
        if (!quote.isNull()) {
            if (c == quote) quote = {};
            else word += c;
            started = true;
        } else if (c == '\'' || c == '"') { quote = c; started = true; }
        else if (configLine && c == '#' && !started) break;
        // wordexp rejects unquoted shell operators. Never evaluate expansions.
        else if (configLine && QString("|&;<>(){}").contains(c)) return {};
        else if (c.isSpace()) {
            if (started) result.append(word);
            word.clear(); started = false;
        } else { word += c; started = true; }
    }
    if (!quote.isNull() || escaped) return {};
    if (started) result.append(word);
    return result;
}

QStringList commands(const QString &text)
{
    QStringList result;
    QString part;
    QChar quote;
    bool escaped = false, comment = false, wordStarted = false;
    for (const auto c : text) {
        if (comment) {
            if (c != '\n') continue;
            comment = false;
        }
        if (escaped) { part += c; escaped = false; wordStarted = true; continue; }
        if (c == '\\' && quote != '\'') { part += c; escaped = true; continue; }
        if (!quote.isNull()) {
            part += c;
            if (c == quote) quote = {};
        } else if (c == '\'' || c == '"') { quote = c; part += c; wordStarted = true; }
        else if (c == '#' && !wordStarted) comment = true;
        else if (c == ';' || c == '&' || c == '|' || c == '\n') {
            result.append(part); part.clear(); wordStarted = false;
        } else { part += c; wordStarted = !c.isSpace(); }
    }
    result.append(part);
    return result;
}

bool commandOff(const QString &command, int depth)
{
    if (depth > includeLimit) return false;
    for (const auto &part : commands(command)) {
        auto tokens = words(part).value_or(QStringList());
        if (tokens.isEmpty()) continue;
        if (tokens.first() == "exec" || tokens.first() == "command") tokens.removeFirst();
        if (tokens.isEmpty()) continue;
        const auto executable = QFileInfo(tokens.takeFirst()).fileName();
        const auto args = tokens.join(' ');
        if ((executable == "sh" || executable == "bash") && tokens.size() == 2 && tokens.first() == "-c") {
            if (commandOff(tokens.last(), depth + 1)) return true;
        }
        if (executable == "niri" && QRegularExpression(R"(^msg\s+action\s+power-off-monitors(?:\s|$))").match(args).hasMatch()) return true;
        if (executable == "hyprctl" && (QRegularExpression(R"(^dispatch\s+dpms\s+off(?:\s|$))").match(args).hasMatch()
            || QRegularExpression(R"(^dispatch\s+hl\.dsp\.dpms\(\s*\{\s*action\s*=\s*["'](?:off|disable)["']\s*[,}]?)").match(args).hasMatch())) return true;
        if (executable == "swaymsg" && QRegularExpression(R"(^(?:--\s+)?output\s+.+\s+(?:power|dpms)\s+off(?:\s|$))").match(args).hasMatch()) return true;
        if (executable == "wlopm" && tokens.contains("--off")) return true;
        if (executable == "noctalia" && args == "msg dpms-off") return true;
    }
    return false;
}

QString substitute(QString text, const QMap<QString, QString> &variables)
{
    // Longest names first: $timeout must not consume $timeoutLong.
    auto keys = variables.keys();
    std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const auto &key : keys) text.replace('$' + key, variables.value(key));
    return text;
}

QString configHome(const QProcessEnvironment &env)
{
    return env.value("XDG_CONFIG_HOME").isEmpty() ? env.value("HOME") + "/.config" : env.value("XDG_CONFIG_HOME");
}

QString expandPath(QString path, const QProcessEnvironment &env, const QString &base = {})
{
    if (path == "~" || path.startsWith("~/")) path.replace(0, 1, env.value("HOME"));
    const QRegularExpression variable(R"(\$\{([A-Za-z_][A-Za-z_0-9]*)\}|\$([A-Za-z_][A-Za-z_0-9]*))");
    auto matches = variable.globalMatch(path);
    QList<QRegularExpressionMatch> list;
    while (matches.hasNext()) list.append(matches.next());
    for (auto it = list.crbegin(); it != list.crend(); ++it)
        path.replace(it->capturedStart(), it->capturedLength(), env.value(it->captured(1).isEmpty() ? it->captured(2) : it->captured(1)));
    return QFileInfo(path).isAbsolute() ? QDir::cleanPath(path) : base.isEmpty() ? QString() : QDir(base).absoluteFilePath(path);
}

QString option(const QStringList &args, const QStringList &names)
{
    for (qsizetype i = 0; i < args.size(); ++i) {
        for (const auto &name : names) {
            if (args[i] == name && i + 1 < args.size()) return args[i + 1];
            if (args[i].startsWith(name + '=')) return args[i].mid(name.size() + 1);
        }
    }
    return {};
}

std::optional<QJsonObject> jsonFile(const QString &path)
{
    const auto bytes = readFile(path);
    if (!bytes) return {};
    const auto document = QJsonDocument::fromJson(*bytes);
    return document.isObject() ? std::optional(document.object()) : std::nullopt;
}

QJsonObject merge(QJsonObject base, const QJsonObject &overlay)
{
    for (auto it = overlay.begin(); it != overlay.end(); ++it) {
        base[it.key()] = it->isObject() && base.value(it.key()).isObject()
            ? QJsonValue(merge(base.value(it.key()).toObject(), it->toObject())) : *it;
    }
    return base;
}

struct ReadBudget {
    QSet<QString> seen;
    qint64 bytes = 0;
    bool failed = false;
    std::optional<QString> read(const QString &path, int depth)
    {
        const auto canonical = QFileInfo(path).canonicalFilePath();
        if (seen.contains(canonical)) return {};
        if (depth > includeLimit || seen.size() >= filesLimit || canonical.isEmpty()) { failed = true; return {}; }
        seen.insert(canonical);
        const auto contents = readFile(path);
        if (!contents || (bytes += contents->size()) > 4 * fileLimit) { failed = true; return {}; }
        return QString::fromUtf8(*contents);
    }
};

QStringList matchingFiles(const QString &path, const QString &filter = {})
{
    const QFileInfo info(path);
    if (!filter.isEmpty()) return QDir(path).entryList({filter}, QDir::Files, QDir::Name);
    return info.dir().entryList({info.fileName()}, QDir::Files, QDir::Name);
}

QString hypridleContents(const QString &path, const QProcessEnvironment &env, ReadBudget &budget,
                        QMap<QString, QString> &variables, int depth = 0)
{
    const auto contents = budget.read(path, depth);
    if (!contents) return {};
    QString result;
    for (const auto &raw : contents->split('\n')) {
        const auto line = uncomment(raw);
        const auto equal = line.indexOf('=');
        const auto key = line.left(equal).trimmed();
        const auto value = substitute(line.mid(equal + 1).trimmed(), variables);
        if (equal >= 0 && key.startsWith('$')) variables.insert(key.mid(1), value);
        if (equal >= 0 && key == "source") {
            const auto included = expandPath(value, env, QFileInfo(path).absolutePath());
            for (const auto &file : matchingFiles(included))
                result += hypridleContents(QFileInfo(included).dir().filePath(file), env, budget, variables, depth + 1);
        } else result += (equal >= 0 ? key + " = " + value : line) + '\n';
    }
    return result;
}

}
namespace IdleToolConfig {
int swayidle(const IdleToolProcess &p, bool)
{
    auto path = option(p.arguments, {"-C"});
    if (path.isEmpty()) {
        for (const auto &candidate : {configHome(p.environment) + "/swayidle/config",
                 p.environment.value("HOME") + "/.swayidle/config", QString("/etc/swayidle/config")}) {
            if (QFileInfo(candidate).isReadable()) { path = candidate; break; }
        }
    }
    const auto contents = readFile(expandPath(path, p.environment, p.environment.value("PWD")));
    return MonitorSleepParsing::swayidle(p.arguments, contents ? QString::fromUtf8(*contents) : QString());
}

int hypridle(const IdleToolProcess &p, bool)
{
    auto path = option(p.arguments, {"-c", "--config"});
    if (path.isEmpty()) {
        // hyprutils 0.11 findConfig: XDG home, HOME, XDG dirs, /etc/xdg.
        QStringList roots;
        const auto &env = p.environment;
        if (QFileInfo(env.value("XDG_CONFIG_HOME")).isAbsolute()) roots.append(env.value("XDG_CONFIG_HOME"));
        if (QFileInfo(env.value("HOME")).isAbsolute()) roots.append(env.value("HOME") + "/.config");
        roots.append(env.value("XDG_CONFIG_DIRS").split(':', Qt::SkipEmptyParts));
        roots.append("/etc/xdg");
        for (const auto &root : roots) {
            const auto candidate = root + "/hypr/hypridle.conf";
            if (QFileInfo::exists(candidate)) { path = candidate; break; }
        }
    }
    ReadBudget budget;
    QMap<QString, QString> variables;
    const auto contents = hypridleContents(expandPath(path, p.environment, p.environment.value("PWD")), p.environment, budget, variables);
    return budget.failed ? 0 : MonitorSleepParsing::hypridle(contents);
}

int detectShell(const IdleToolProcess &p, const QString &name, const QString &prefix)
{
    const auto &env = p.environment;
    const auto dir = env.value(prefix + "_CONFIG_DIR", configHome(env) + '/' + name);
    auto data = jsonFile(env.value(prefix + "_SETTINGS_FILE", dir + "/settings.json"));
    if (QFileInfo::exists(env.value(prefix + "_SETTINGS_FILE", dir + "/settings.json")) && !data) return 0;
    if (prefix == "ATMOSPHERA") {
        const auto override = jsonFile(dir + "/settings/idle.json");
        if (QFileInfo::exists(dir + "/settings/idle.json") && !override) return 0;
        if (override) data = merge(data.value_or(QJsonObject()), {{"idle", *override}});
    }
    return data ? MonitorSleepParsing::shellIdle(*data) : 0;
}
int atmosphera(const IdleToolProcess &p, bool) { return detectShell(p, "atmosphera", "ATMOSPHERA"); }
int legacyNoctalia(const IdleToolProcess &p, bool) { return detectShell(p, "noctalia", "NOCTALIA"); }

int dank(const IdleToolProcess &p, bool onBattery)
{
    const auto home = configHome(p.environment);
    const auto dir = QFileInfo::exists(home + "/dms/settings.json")
        ? home + "/dms" : home + "/DankMaterialShell";
    const auto base = jsonFile(dir + "/settings.json");
    if (QFileInfo::exists(dir + "/settings.json") && !base) return 0;
    auto settings = base.value_or(QJsonObject());
    int count = 0;
    for (const auto &file : matchingFiles(dir + "/config.d", "*.json")) {
        if (++count > filesLimit) return 0;
        if (const auto overlay = jsonFile(dir + "/config.d/" + file)) {
            // SettingsData uses Object.assign, not a recursive merge.
            for (auto it = overlay->begin(); it != overlay->end(); ++it) settings[it.key()] = *it;
        } else return 0;
    }
    return MonitorSleepParsing::dank(settings, onBattery);
}

int caelestia(const IdleToolProcess &p, bool)
{
    const auto path = configHome(p.environment) + "/caelestia/shell.json";
    if (!QFileInfo::exists(path)) return 300;
    const auto settings = jsonFile(path);
    return settings ? MonitorSleepParsing::caelestia(*settings) : 0;
}

// Noctalia 5 uses TOML. Frame whole values, then interpret only the settings
// this reader owns. Unsupported values at those paths must not expose a
// lower-layer timer; unrelated options must not hide one.
using Toml = QMap<QStringList, QVariant>;
const QStringList invalidToml{QStringLiteral("@invalid")};
enum class TomlSetting { Ignored, Container, Boolean, Number, String, Files };
TomlSetting noctaliaSetting(const QStringList &parts)
{
    if (parts == QStringList{"idle"} || parts == QStringList{"idle", "behavior"} || parts == QStringList{"include"}
        || (parts.size() == 3 && parts[0] == "idle" && parts[1] == "behavior"))
        return TomlSetting::Container;
    if (parts == QStringList{"include", "files"}) return TomlSetting::Files;
    if (parts == QStringList{"include", "autoload"}) return TomlSetting::Boolean;
    if (parts.size() != 4 || parts[0] != "idle" || parts[1] != "behavior") return TomlSetting::Ignored;
    if (parts[3] == "enabled") return TomlSetting::Boolean;
    if (parts[3] == "timeout" || parts[3] == "locked_timeout") return TomlSetting::Number;
    if (parts[3] == "action" || parts[3] == "command") return TomlSetting::String;
    return TomlSetting::Ignored;
}
QString tomlString(const QString &text)
{
    if (text.startsWith('\'') && text.endsWith('\'') && text.size() >= 2) return text.mid(1, text.size() - 2);
    const auto array = QJsonDocument::fromJson(('[' + text + ']').toUtf8());
    return array.isArray() && array.array().size() == 1 && array.array().first().isString() ? array.array().first().toString() : QString();
}
std::optional<QString> tomlQuotedKey(const QString &text, qsizetype &position)
{
    const auto quote = text[position++];
    QString result;
    while (position < text.size()) {
        auto c = text[position++];
        if (c == quote) return result;
        if ((c.unicode() < 0x20 && c != '\t') || c.unicode() == 0x7f) return {};
        if (quote == '"' && c == '\\') {
            if (position == text.size()) return {};
            c = text[position++];
            if (c == 'u' || c == 'U') {
                const int width = c == 'u' ? 4 : 8;
                const auto digits = text.mid(position, width);
                if (digits.size() != width || !QRegularExpression("^[0-9A-Fa-f]+$").match(digits).hasMatch()) return {};
                bool ok = false;
                const auto value = digits.toUInt(&ok, 16);
                if (!ok || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return {};
                const char32_t codepoint = value;
                result += QString::fromUcs4(&codepoint, 1);
                position += width;
                continue;
            }
            if (c == 'b') c = '\b';
            else if (c == 't') c = '\t';
            else if (c == 'n') c = '\n';
            else if (c == 'f') c = '\f';
            else if (c == 'r') c = '\r';
            else if (c != '"' && c != '\\') return {};
        }
        result += c;
    }
    return {};
}
QStringList tomlKey(const QString &text)
{
    QStringList parts;
    qsizetype position = 0;
    while (true) {
        while (position < text.size() && (text[position] == ' ' || text[position] == '\t')) ++position;
        if (position == text.size()) return {};
        if (text[position] == '"' || text[position] == '\'') {
            const auto part = tomlQuotedKey(text, position);
            if (!part) return {};
            parts.append(*part);
        } else {
            const auto match = QRegularExpression("^[A-Za-z0-9_-]+").match(text.mid(position));
            if (!match.hasMatch()) return {};
            parts.append(match.captured());
            position += match.capturedLength();
        }
        while (position < text.size() && (text[position] == ' ' || text[position] == '\t')) ++position;
        if (position == text.size()) return parts;
        if (text[position++] != '.') return {};
    }
}
qsizetype tomlKeySeparator(const QString &text)
{
    QChar quote;
    bool escaped = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = text[i];
        if (escaped) { escaped = false; continue; }
        if (quote == '"' && c == '\\') { escaped = true; continue; }
        if (!quote.isNull()) { if (c == quote) quote = {}; }
        else if (c == '"' || c == '\'') quote = c;
        else if (c == '=') return i;
    }
    return -1;
}

struct TomlValue {
    QString text, brackets;
    QChar quote;
    bool multiline = false;
    bool escaped = false;
    bool invalid = false;

    void append(const QString &line)
    {
        for (qsizetype i = 0; i < line.size(); ++i) {
            const auto c = line[i];
            if (!quote.isNull()) {
                text += c;
                if (escaped) { escaped = false; continue; }
                if (quote == '"' && c == '\\') { escaped = true; continue; }
                if (c != quote) continue;
                if (!multiline) { quote = {}; continue; }
                qsizetype count = 1;
                while (i + count < line.size() && line[i + count] == quote) ++count;
                if (count >= 3) {
                    text += line.mid(i + 1, count - 1);
                    i += count - 1;
                    quote = {};
                    multiline = false;
                }
                continue;
            }
            if (c == '#') break;
            text += c;
            if (c == '"' || c == '\'') {
                quote = c;
                if (line.mid(i, 3) == QString(3, c)) {
                    multiline = true;
                    text += QString(2, c);
                    i += 2;
                }
            } else if (c == '[' || c == '{') brackets += c;
            else if (c == ']' || c == '}') {
                const auto opening = c == ']' ? '[' : '{';
                if (brackets.isEmpty() || brackets.back() != opening) invalid = true;
                else brackets.chop(1);
            }
        }
        if (!quote.isNull() && !multiline) invalid = true;
        text += '\n';
        escaped = false;
    }

    bool complete() const { return quote.isNull() && brackets.isEmpty(); }
};

Toml tomlFields(const QString &contents)
{
    Toml result;
    QSet<QStringList> declaredTables;
    QStringList section, key;
    TomlValue pending;
    const auto invalid = [] { return Toml{{invalidToml, true}}; };
    for (const auto &raw : contents.split('\n')) {
        if (key.isEmpty()) {
            const auto line = uncomment(raw);
            if (line.isEmpty()) continue;
            if (line.startsWith('[') && line.endsWith(']')) {
                const bool array = line.startsWith("[[") && line.endsWith("]]");
                const int width = array ? 2 : 1;
                section = tomlKey(line.mid(width, line.size() - 2 * width));
                if (section.isEmpty()) return invalid();
                if (array) {
                    if (noctaliaSetting(section) != TomlSetting::Ignored) return invalid();
                } else {
                    if (declaredTables.contains(section)) return invalid();
                    declaredTables.insert(section);
                }
                continue;
            }
            const auto equal = tomlKeySeparator(raw);
            if (equal < 0) return invalid();
            key = tomlKey(raw.left(equal));
            if (key.isEmpty()) return invalid();
            if (!section.isEmpty()) key = section + key;
            pending.append(raw.mid(equal + 1));
        } else {
            pending.append(raw);
        }
        if (pending.invalid) return invalid();
        if (!pending.complete()) continue;
        const auto value = pending.text.trimmed();
        pending = {};
        const auto field = key;
        key.clear();
        const auto setting = noctaliaSetting(field);
        if (setting == TomlSetting::Ignored) continue;
        if (setting == TomlSetting::Container) return invalid();
        key = field;
        if (result.contains(key)) return invalid();
        if (value.contains("\"\"\"") || value.contains("'''")) return invalid();
        if (setting == TomlSetting::Files) {
            QStringList files;
            if (!value.startsWith('[') || !value.endsWith(']')) return invalid();
            const QRegularExpression quoted(R"toml("((?:\\.|[^"\\])*)"|'([^']*)')toml");
            auto inner = value.mid(1, value.size() - 2).trimmed();
            while (!inner.isEmpty()) {
                const auto match = quoted.match(inner);
                if (!match.hasMatch() || match.capturedStart() != 0) return invalid();
                files.append(tomlString(match.captured()));
                inner = inner.mid(match.capturedLength()).trimmed();
                if (inner.isEmpty()) break;
                if (!inner.startsWith(',')) return invalid();
                inner = inner.mid(1).trimmed();
            }
            result[key] = files;
        } else if (setting == TomlSetting::Boolean) {
            if (value != "true" && value != "false") return invalid();
            result[key] = value == "true";
        } else if (setting == TomlSetting::String) {
            const auto string = tomlString(value);
            if (string.isNull()) return invalid();
            result[key] = string;
        }
        else {
            bool ok = false;
            const auto number = value.toDouble(&ok);
            if (ok && std::isfinite(number)) result[key] = number;
            else return invalid();
        }
        key.clear();
    }
    if (!key.isEmpty()) return invalid();
    return result;
}

void overlayToml(Toml &base, const Toml &overlay)
{
    for (auto it = overlay.begin(); it != overlay.end(); ++it) {
        for (auto old = base.begin(); old != base.end();) {
            if (old.key().size() > it.key().size() && old.key().mid(0, it.key().size()) == it.key()) old = base.erase(old);
            else ++old;
        }
        base[it.key()] = *it;
    }
}
Toml loadToml(const QString &path, const QProcessEnvironment &env, ReadBudget &budget, int depth = 0)
{
    const auto text = budget.read(path, depth);
    if (!text) return {};
    const auto fields = tomlFields(*text);
    Toml result;
    for (const auto &entry : fields.value({"include", "files"}).toStringList()) {
        const auto included = expandPath(entry, env, QFileInfo(path).absolutePath());
        if (QFileInfo(included).isDir()) {
            for (const auto &file : matchingFiles(included, "*.toml"))
                overlayToml(result, loadToml(included + '/' + file, env, budget, depth + 1));
        } else overlayToml(result, loadToml(included, env, budget, depth + 1));
    }
    overlayToml(result, fields);
    return result;
}
void loadTomlDirectory(Toml &result, const QString &path, const QProcessEnvironment &env, ReadBudget &budget)
{
    const auto files = matchingFiles(path, "*.toml");
    QStringList selected;
    for (const auto &file : files) {
        if (const auto text = readFile(path + '/' + file); text && tomlFields(QString::fromUtf8(*text)).value({"include", "autoload"}) == QVariant(false))
            selected.append(file);
    }
    for (const auto &file : selected.isEmpty() ? files : selected)
        overlayToml(result, loadToml(path + '/' + file, env, budget));
}
int noctalia(const IdleToolProcess &p, bool)
{
    Toml fields;
    ReadBudget budget;
    const auto &env = p.environment;
    auto system = env.value("XDG_CONFIG_DIRS", "/etc/xdg").split(':', Qt::SkipEmptyParts);
    for (auto it = system.crbegin(); it != system.crend(); ++it)
        loadTomlDirectory(fields, *it + "/noctalia", env, budget);
    loadTomlDirectory(fields, env.value("NOCTALIA_CONFIG_HOME", configHome(env)) + "/noctalia", env, budget);
    const auto state = env.value("NOCTALIA_STATE_HOME", env.value("XDG_STATE_HOME", env.value("HOME") + "/.local/state"));
    // State is an independent final layer, even when a declarative file also
    // included it. Include-cycle deduplication must not consume that overlay.
    ReadBudget stateBudget;
    if (QFileInfo::exists(state + "/noctalia/settings.toml"))
        if (const auto text = stateBudget.read(state + "/noctalia/settings.toml", 0))
            overlayToml(fields, tomlFields(*text)); // state layer never follows includes
    if (budget.failed || stateBudget.failed || fields.contains(invalidToml)) return 0;
    QSet<QStringList> behaviors;
    for (auto it = fields.begin(); it != fields.end(); ++it)
        if (it.key().size() == 4 && it.key()[0] == "idle" && it.key()[1] == "behavior") behaviors.insert(it.key().mid(0, 3));
    int result = 0;
    for (const auto &behavior : behaviors) {
        const auto enabled = fields.value(behavior + QStringList{"enabled"}, true);
        if (enabled.metaType().id() != QMetaType::Bool) return 0;
        if (!enabled.toBool()) continue;
        const auto timeout = fields.value(behavior + QStringList{"timeout"}, 0.0);
        const auto lockedTimeout = fields.value(behavior + QStringList{"locked_timeout"}, 0.0);
        const auto actionValue = fields.value(behavior + QStringList{"action"}, "command");
        if (timeout.metaType().id() != QMetaType::Double || lockedTimeout.metaType().id() != QMetaType::Double
            || actionValue.metaType().id() != QMetaType::QString) return 0;
        const auto action = actionValue.toString();
        if (action != "screen_off" && (action != "command" || !turnsMonitorsOff(fields.value(behavior + QStringList{"command"}).toString()))) continue;
        // Noctalia's locked timeout follows its own lock screen, not Aerial.
        result = earlier(result, secondsValue(timeout.toString()));
    }
    return result;
}

QString identify(const IdleToolProcess &p)
{
    if (p.name == "swayidle" || p.name == "hypridle") return p.name;
    if (p.name == "noctalia") return "noctalia-native";
    if (p.name == "noctalia-shell" || p.name == ".noctalia-shell-wrapped") return "noctalia";
    if (p.name == "caelestia-shell" || p.name == ".caelestia-shell-wrapped") return "caelestia";
    if (p.name != "qs" && p.name != "quickshell" && p.name != ".quickshell-wrapped" && p.name != ".qs-wrapped") return {};
    auto config = option(p.arguments, {"-p", "--path"});
    if (config.isEmpty()) config = p.environment.value("QS_CONFIG_PATH");
    if (config.isEmpty()) {
        config = option(p.arguments, {"-c", "--config"});
        if (config.isEmpty()) config = p.environment.value("QS_CONFIG_NAME", "default");
        auto manifest = option(p.arguments, {"-m", "--manifest"});
        if (manifest.isEmpty()) manifest = p.environment.value("QS_MANIFEST", configHome(p.environment) + "/quickshell/manifest.conf");
        if (const auto text = readFile(expandPath(manifest, p.environment, p.environment.value("PWD")))) {
            for (const auto &line : QString::fromUtf8(*text).split('\n')) {
                const auto equal = line.indexOf('=');
                if (equal >= 0 && line.left(equal).trimmed() == config) {
                    config = line.mid(equal + 1).trimmed(); break;
                }
            }
        }
    }
    // Match a path component/config name, not arbitrary arguments containing it.
    for (const auto &part : config.split('/')) {
        const auto name = part.toLower();
        if (name == "noctalia-shell") return "noctalia";
        if (name == "caelestia-shell") return "caelestia";
        if (name == "atmosphera" || name == "noctalia" || name == "caelestia" || name == "dms"
            || name == "dankmaterialshell") return name == "dankmaterialshell" ? "dms" : name;
    }
    return {};
}
}

bool turnsMonitorsOff(const QString &command) { return commandOff(command, 0); }

namespace MonitorSleepParsing {
std::optional<int> swayidleTokens(const QStringList &tokens)
{
    int result = 0;
    for (qsizetype i = 0; i < tokens.size();) {
        const auto token = tokens[i++];
        if (token == "-w" || token == "-d") continue;
        if ((token == "-C" || token == "-S") && i < tokens.size()) { ++i; continue; }
        if (token == "timeout" && i + 1 < tokens.size()) {
            const auto seconds = secondsValue(tokens[i++]);
            if (turnsMonitorsOff(tokens[i++])) result = earlier(result, seconds);
            if (i < tokens.size() && tokens[i] == "resume") {
                if (i + 1 >= tokens.size()) return {};
                i += 2;
            }
        } else if ((token == "before-sleep" || token == "after-resume" || token == "lock" || token == "unlock" || token == "idlehint") && i < tokens.size()) ++i;
        else return {};
    }
    return result;
}
int swayidle(const QStringList &arguments, const QString &contents)
{
    const auto commandLine = swayidleTokens(arguments).value_or(0);
    int config = 0;
    for (const auto &line : contents.split('\n')) {
        const auto tokens = words(line, true);
        if (!tokens) return commandLine;
        const auto seconds = swayidleTokens(*tokens);
        if (!seconds) return commandLine;
        config = earlier(config, *seconds);
    }
    return earlier(commandLine, config);
}
int hypridle(const QString &contents)
{
    int result = 0, timeout = 0;
    bool listener = false;
    QString command;
    QMap<QString, QString> variables;
    for (const auto &raw : contents.split('\n')) {
        const auto line = uncomment(raw);
        if (line == "listener {") { listener = true; timeout = 0; command.clear(); continue; }
        if (line == "}") {
            if (listener && turnsMonitorsOff(command)) result = earlier(result, timeout);
            listener = false; continue;
        }
        const auto equal = line.indexOf('=');
        if (equal < 0) continue;
        const auto key = line.left(equal).trimmed();
        const auto value = substitute(line.mid(equal + 1).trimmed(), variables);
        if (key.startsWith('$')) variables[key.mid(1)] = value;
        else if (listener && key == "timeout") timeout = secondsValue(value);
        else if (listener && key == "on-timeout") command = value;
    }
    return listener ? 0 : result;
}
int shellIdle(const QJsonObject &settings)
{
    const auto idle = settings.value("idle").toObject();
    if (!validField(idle, "enabled", QJsonValue::Bool) || !validField(idle, "screenOffTimeout", QJsonValue::Double)
        || !validField(idle, "customCommands", QJsonValue::String)) return 0;
    if (!idle.value("enabled").toBool(false)) return 0;
    int result = jsonSeconds(idle.value("screenOffTimeout"));
    const auto customText = idle.value("customCommands").toString();
    const auto customDocument = QJsonDocument::fromJson(customText.toUtf8());
    if (!customText.isEmpty() && !customDocument.isArray()) return 0;
    const auto custom = customDocument.array();
    for (const auto &item : custom) {
        const auto row = item.toObject();
        if (turnsMonitorsOff(row.value("command").toString()))
            result = earlier(result, jsonSeconds(row.value("timeout")));
    }
    return result;
}
int dank(const QJsonObject &settings, bool onBattery)
{
    return jsonSeconds(settings.value(onBattery ? "batteryMonitorTimeout" : "acMonitorTimeout"));
}
int caelestia(const QJsonObject &settings)
{
    if (!validField(settings, "general", QJsonValue::Object)) return 0;
    const auto general = settings.value("general").toObject();
    if (!validField(general, "idle", QJsonValue::Object)) return 0;
    const auto idle = general.value("idle").toObject();
    if (!idle.contains("timeouts")) return 300;
    if (!idle.value("timeouts").isArray()) return 0;
    int result = 0;
    for (const auto &item : idle.value("timeouts").toArray()) {
        const auto row = item.toObject();
        if (!item.isObject() || !validField(row, "enabled", QJsonValue::Bool)
            || !validField(row, "timeout", QJsonValue::Double)) return 0;
        if (!row.value("enabled").toBool(true)) continue;
        const auto action = row.value("idleAction");
        QString command;
        if (action.isString()) {
            // Strings are Hyprland dispatchers; only arrays execute programs.
            auto dispatcher = action.toString();
            dispatcher.replace('\'', "'\\''");
            command = "hyprctl dispatch '" + dispatcher + '\'';
        }
        else if (action.isArray()) {
            QStringList quoted;
            for (const auto &arg : action.toArray()) {
                if (!arg.isString()) return 0;
                auto text = arg.toString(); text.replace('\'', "'\\''");
                quoted.append('\'' + text + '\'');
            }
            command = quoted.join(' ');
        }
        if (turnsMonitorsOff(command))
            result = earlier(result, row.contains("timeout") ? jsonSeconds(row.value("timeout")) : 300);
    }
    return result;
}
}
}
