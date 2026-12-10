#include "nimbus/api/Protocol.hpp"
#include <QStringDecoder>
#include <charconv>
#include <openssl/crypto.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

namespace nimbus::api {
namespace {
class Parser {
    const QByteArray& b;
    qsizetype p = 0;
    unsigned members = 0;
    const unsigned maxMembers;
    void ws() { while (p < b.size() && (b[p]==' ' || b[p]=='\n' || b[p]=='\r' || b[p]=='\t')) ++p; }
    bool hex(unsigned& n) {
        n=0;
        for(int i=0;i<4;++i) {
            if(p==b.size()) return false;
            const char c=b[p++];
            const int v=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
            if(v<0) return false;
            n=n*16+unsigned(v);
        }
        return true;
    }
    bool str(QByteArray& out) {
        if(p==b.size() || b[p++]!='"') return false;
        while(p<b.size()) {
            const unsigned char c=b[p++];
            if(c=='"') {
                QStringDecoder decoder(QStringDecoder::Utf8,QStringConverter::Flag::Stateless);
                const QString text=decoder.decode(out);
                Q_UNUSED(text);
                return !decoder.hasError() && out.size()<=65536;
            }
            if(c<32) return false;
            if(c!='\\') out.append(char(c));
            else {
                if(p==b.size()) return false;
                const char e=b[p++];
                switch(e) {
                case '"': case '\\': case '/': out.append(e); break;
                case 'b': out.append('\b'); break;
                case 'f': out.append('\f'); break;
                case 'n': out.append('\n'); break;
                case 'r': out.append('\r'); break;
                case 't': out.append('\t'); break;
                case 'u': {
                    unsigned cp=0;
                    if(!hex(cp)) return false;
                    if(cp>=0xd800 && cp<=0xdbff) {
                        if(p+2>b.size() || b.mid(p,2)!="\\u") return false;
                        p+=2;
                        unsigned low=0;
                        if(!hex(low) || low<0xdc00 || low>0xdfff) return false;
                        cp=0x10000+((cp-0xd800)<<10)+(low-0xdc00);
                    } else if(cp>=0xdc00 && cp<=0xdfff) return false;
                    const char32_t u=cp;
                    out+=QString::fromUcs4(&u,1).toUtf8();
                    break;
                }
                default: return false;
                }
            }
            if(out.size()>65536) return false;
        }
        return false;
    }
    bool val(Json& out, unsigned depth) {
        ws();
        if(depth>16 || p==b.size()) return false;
        const char c=b[p];
        if(c=='"') { QByteArray s; if(!str(s)) return false; out=Json(s); return true; }
        if(c=='{' || c=='[') {
            ++p; ws();
            Json::Object obj; Json::Array arr;
            const char end=c=='{'?'}':']';
            if(p<b.size() && b[p]==end) { ++p; out=c=='{'?Json(obj):Json(arr); return true; }
            for(;;) {
                QByteArray key;
                if(c=='{') {
                    if(++members>maxMembers || !str(key)) return false;
                    ws(); if(p==b.size() || b[p++]!=':') return false;
                } else if(arr.size()>=256) return false;
                Json v; if(!val(v,depth+1)) return false;
                if(c=='{') { if(!obj.emplace(key,std::move(v)).second) return false; }
                else arr.push_back(std::move(v));
                ws(); if(p==b.size()) return false;
                const char sep=b[p++];
                if(sep==end) break;
                if(sep!=',') return false;
                ws();
            }
            out=c=='{'?Json(obj):Json(arr); return true;
        }
        for(const auto& literal : {QByteArray("true"),QByteArray("false"),QByteArray("null")}) {
            if(b.mid(p,literal.size())==literal) {
                p+=literal.size();
                out=literal=="null"?Json(nullptr):Json(literal=="true");
                return true;
            }
        }
        const qsizetype start=p;
        if(b[p]=='-') ++p;
        if(p==b.size() || b[p]<'0' || b[p]>'9') return false;
        if(b[p]=='0') ++p;
        else while(p<b.size() && b[p]>='0' && b[p]<='9') ++p;
        const QByteArray num=b.mid(start,p-start);
        if(num=="-0") return false;
        std::int64_t n=0;
        const auto r=std::from_chars(num.constData(),num.constData()+num.size(),n);
        if(r.ec!=std::errc() || r.ptr!=num.constData()+num.size()) return false;
        out=Json(n); return true;
    }
public:
    explicit Parser(const QByteArray& input,unsigned limit=128):b(input),maxMembers(limit) {}
    bool run(Json& out) { if(b.isEmpty() || b.size()>MaxFrame || !val(out,1)) return false; ws(); return p==b.size(); }
};
QByteArray quote(const QByteArray& s) {
    QByteArray o="\"";
    const char* hex="0123456789abcdef";
    for(unsigned char c:s) {
        if(c=='"' || c=='\\') { o+='\\'; o+=char(c); }
        else if(c<32) { o+="\\u00"; o+=hex[c>>4]; o+=hex[c&15]; }
        else o+=char(c);
    }
    return o+'"';
}
}
bool parse(const QByteArray& bytes, Json& result) { return Parser(bytes).run(result); }
bool parseResponse(const QByteArray& bytes, Json& result) { return Parser(bytes,16384).run(result); }
QByteArray canonical(const Json& j) {
    if(std::holds_alternative<std::nullptr_t>(j.value)) return "null";
    if(const auto* v=std::get_if<bool>(&j.value)) return *v?"true":"false";
    if(const auto* v=j.integer()) return QByteArray::number(qlonglong(*v));
    if(const auto* v=j.string()) return quote(*v);
    QByteArray out;
    if(const auto* obj=j.object()) {
        out="{";
        for(const auto& [k,v]:*obj) { if(out.size()>1) out+=','; out+=quote(k)+':'+canonical(v); }
        return out+'}';
    }
    out="[";
    for(const auto& v:std::get<Json::Array>(j.value)) { if(out.size()>1) out+=','; out+=canonical(v); }
    return out+']';
}
QByteArray hmac(const QByteArray& secret, const QByteArray& bytes) {
    unsigned int size=0; unsigned char out[EVP_MAX_MD_SIZE];
    if(!HMAC(EVP_sha256(),secret.constData(),int(secret.size()),
             reinterpret_cast<const unsigned char*>(bytes.constData()),size_t(bytes.size()),out,&size)) return {};
    return QByteArray(reinterpret_cast<const char*>(out),size).toHex();
}
bool equalSignature(const QByteArray& expected, const QByteArray& supplied) {
    if(expected.size()!=64 || supplied.size()!=64) return false;
    for(char c:supplied) if(!((c>='0'&&c<='9')||(c>='a'&&c<='f'))) return false;
    return CRYPTO_memcmp(expected.constData(),supplied.constData(),64)==0;
}
QByteArray randomNonce() {
    QByteArray b(32,Qt::Uninitialized);
    if(RAND_bytes(reinterpret_cast<unsigned char*>(b.data()),int(b.size()))!=1) return {};
    return b.toHex();
}
QByteArray signedBytes(const Json::Object& e) {
    Json::Object o;
    for(const auto* key:{"method","path","params","timestamp","nonce","keyId"}) {
        const auto it=e.find(key); if(it==e.end()) return {}; o.emplace(key,it->second);
    }
    return canonical(o);
}
QByteArray frame(const QByteArray& b) {
    const auto n=std::uint32_t(b.size());
    QByteArray out;
    for(int shift=24;shift>=0;shift-=8) out+=char((n>>shift)&255);
    return out+b;
}
}
