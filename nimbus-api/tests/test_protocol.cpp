#include <QtTest>
#include "nimbus/api/Protocol.hpp"
using namespace nimbus::api;
class ProtocolTest : public QObject {
    Q_OBJECT
private slots:
    void canonicalIntegers() {
        Json j;
        QVERIFY(parse("{\"z\":9223372036854775807,\"a\":9007199254740993,\"n\":-9223372036854775808}",j));
        QCOMPARE(canonical(j),QByteArray("{\"a\":9007199254740993,\"n\":-9223372036854775808,\"z\":9223372036854775807}"));
        QVERIFY(parse("{\"\\u0062\":\"\\n\\t\\u0000/\\u00e9\",\"a\":\"\\ud83d\\ude00\"}",j));
        QCOMPARE(canonical(j),QByteArray("{\"a\":\"")+QByteArray::fromHex("f09f9880")+"\",\"b\":\"\\u000a\\u0009\\u0000/"+QByteArray::fromHex("c3a9")+"\"}");
    }
    void rejection() {
        Json j;
        for(const auto& bad:{"-0","01","1.0","1e0","9223372036854775808","-9223372036854775809",
                            "{\"a\":1,\"\\u0061\":2}","\"\\ud800\"","\"\\udc00\"","true false",
                            "{\"a\":1,}","[1,]"})
            QVERIFY2(!parse(bad,j),bad);
        QVERIFY(!parse(QByteArray("\"")+char(0xc0)+char(0x80)+"\"",j));
        for(const auto& suffix:{QByteArray::fromHex("c2"),QByteArray::fromHex("e282"),QByteArray::fromHex("f09f98")}) {
            QVERIFY(!parse("\""+suffix+"\"",j));
            QVERIFY(!parse("{\""+suffix+"\":0}",j));
        }
        QVERIFY(!parse(QByteArray(17,'[')+"0"+QByteArray(17,']'),j));
        QVERIFY(!parse(QByteArray("\"")+QByteArray(65537,'x')+"\"",j));
        QByteArray many="{";
        for(int i=0;i<129;++i) { if(i) many+=','; many+='"'+QByteArray::number(i)+"\":0"; }
        QVERIFY(!parse(many+"}",j));
        many="[";
        for(int i=0;i<257;++i) { if(i) many+=','; many+='0'; }
        QVERIFY(!parse(many+"]",j));
    }
    void vector() {
        // RFC 4231 case 1: public test fixture, not an application credential.
        const auto sig=hmac(QByteArray(20,char(0x0b)),"Hi There");
        QCOMPARE(sig,QByteArray("b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));
        QVERIFY(equalSignature(sig,sig));
        QVERIFY(!equalSignature(sig,sig.toUpper()));
        QVERIFY(!equalSignature(sig,QByteArray(64,'0')));
        Json::Object e{{"method","GET"},{"path","/resources"},{"params",Json::Object{}},
                       {"timestamp",1},{"nonce","abcdefghijklmnop"},{"keyId","one"}};
        const auto a=signedBytes(e); e["keyId"]="two";
        QVERIFY(a!=signedBytes(e));
        QCOMPARE(randomNonce().size(),64);
    }
    void responseMemberBudget() {
        Json::Array rows;
        for(int row=0;row<200;++row) {
            Json::Object fields;
            for(int field=0;field<10;++field) fields.emplace(QByteArray::number(field),row);
            rows.emplace_back(fields);
        }
        const auto wire=canonical(Json::Object{{"status",200},{"code",0},{"body",rows},{"requestId","public"}});
        QVERIFY(wire.size()<MaxFrame);
        Json parsed;
        QVERIFY(!parse(wire,parsed));
        QVERIFY(parseResponse(wire,parsed));
        QCOMPARE(canonical(parsed),wire);
        Json::Object request;
        for(int i=0;i<129;++i) request.emplace(QByteArray::number(i),0);
        QVERIFY(!parse(canonical(request),parsed));
        Json::Array overBudget;
        for(int row=0;row<129;++row) {
            Json::Object fields;
            for(int field=0;field<128;++field) fields.emplace(QByteArray::number(field),0);
            overBudget.emplace_back(fields);
        }
        QVERIFY(!parseResponse(canonical(overBudget),parsed));
        QVERIFY(!parseResponse(QByteArray(17,'[')+"0"+QByteArray(17,']'),parsed));
        QVERIFY(!parseResponse("\""+QByteArray(65537,'x')+"\"",parsed));
        QVERIFY(!parseResponse("["+QByteArray("0,").repeated(256)+"0]",parsed));
    }
};
QTEST_GUILESS_MAIN(ProtocolTest)
#include "test_protocol.moc"
