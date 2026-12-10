#include <QtTest/QTest>
#include <QTemporaryDir>
#include "nimbus/api/RealCloudEngine.hpp"
#include "nimbus/f1/EngineDatabase.hpp"

using namespace nimbus;
using namespace nimbus::contracts;

class DemoBoundaries : public QObject {
    Q_OBJECT
private slots:
    void realStatefulAndRestart() {
        QTemporaryDir dir;
        ManualSimClock clock(1000);
        SeededIdGenerator ids(982);
        AuthContext a;
        a.tenant=makeId<TenantId>(ids); a.actor=makeId<UserId>(ids);
        a.level=AuthenticationLevel::Signed;
        AuthContext b=a; b.tenant=makeId<TenantId>(ids);
        ResourceId group;
        ResourceId vm, neighbor;
        {
            api::RealCloudEngine engine(dir.filePath("engine.sqlite"),clock,ids,nullptr,nullptr,nullptr);
            QVERIFY(engine.seedDemoTenant(a.tenant,"a"));
            ResourceSpec spec; spec.kind=ResourceKind::SecurityGroup;
            spec.name="boundary"; spec.desired=DesiredState::Present;
            const auto created=engine.createResource(a,spec,"group");
            QVERIFY(created); group=created.value();
            QVERIFY(!engine.evaluateSecurityGroup(a,group,true,"tcp",443,"10.0.0.2").value());
            SecurityGroupRule rule;
            rule.ingress=true; rule.protocol="tcp"; rule.portFrom=443; rule.portTo=443;
            rule.cidr="10.0.0.0/24"; rule.stateful=true;
            QVERIFY(engine.configureSecurityGroup(a,group,{rule}));
            QCOMPARE(engine.configureSecurityGroup(b,group,{rule}).code(),ErrorCode::NotFound);
            QCOMPARE(engine.evaluateSecurityGroup(b,group,true,"tcp",443,"10.0.0.2").code(),ErrorCode::NotFound);
            QVERIFY(!engine.evaluateSecurityGroup(a,group,false,"tcp",443,"10.0.0.2").value());
            QVERIFY(!engine.evaluateSecurityGroup(a,group,true,"tcp",22,"10.0.0.2").value());
            QVERIFY(engine.evaluateSecurityGroup(a,group,true,"tcp",443,"10.0.0.2").value());
            QVERIFY(engine.evaluateSecurityGroup(a,group,false,"tcp",443,"10.0.0.2").value());
            QVERIFY(!engine.evaluateSecurityGroup(a,group,false,"tcp",443,"10.0.0.3").value());
            clock.advance(120000);
            QVERIFY(!engine.evaluateSecurityGroup(a,group,false,"tcp",443,"10.0.0.2").value());
            QCOMPARE(engine.evaluateSecurityGroup(a,group,true,"tcp",65536,"10.0.0.2").code(),ErrorCode::InvalidArgument);
            rule.cidr="bad";
            QCOMPARE(engine.configureSecurityGroup(a,group,{rule}).code(),ErrorCode::InvalidArgument);
            QVERIFY(engine.evaluateSecurityGroup(a,group,true,"tcp",443,"10.0.0.2").value());
            ResourceSpec machine;
            machine.kind=ResourceKind::VirtualMachine; machine.name="attached";
            machine.image="v1"; machine.desired=DesiredState::Running;
            machine.requested={100,64,0};
            machine.tags["nimbus/securityGroup"]=group.toString();
            const auto attached=engine.createResource(a,machine,"attached");
            QVERIFY(attached); vm=attached.value();
            machine.name="neighbor";
            const auto other=engine.createResource(a,machine,"neighbor");
            QVERIFY(other); neighbor=other.value();
            QVERIFY(!engine.evaluateResourceTraffic(a,vm,false,"tcp",443,"10.0.0.2").value());
            QVERIFY(engine.evaluateResourceTraffic(a,vm,true,"tcp",443,"10.0.0.2").value());
            QVERIFY(engine.evaluateResourceTraffic(a,vm,false,"tcp",443,"10.0.0.2").value());
            QVERIFY(!engine.evaluateResourceTraffic(a,neighbor,false,"tcp",443,"10.0.0.2").value());
            QCOMPARE(engine.evaluateResourceTraffic(b,vm,true,"tcp",443,"10.0.0.2").code(),ErrorCode::NotFound);
            machine.tags["nimbus/securityGroup"]=vm.toString();
            QCOMPARE(engine.createResource(a,machine,"wrong-kind").code(),ErrorCode::InvalidArgument);
            machine.tags["nimbus/securityGroup"]=makeId<ResourceId>(ids).toString();
            QCOMPARE(engine.createResource(a,machine,"missing").code(),ErrorCode::NotFound);
            machine.tags["nimbus/securityGroup"]=group.toString();
            QCOMPARE(engine.createResource(b,machine,"foreign").code(),ErrorCode::NotFound);
        }
        api::RealCloudEngine restarted(dir.filePath("engine.sqlite"),clock,ids,nullptr,nullptr,nullptr);
        QVERIFY(!restarted.evaluateSecurityGroup(a,group,false,"tcp",443,"10.0.0.2").value());
        QVERIFY(!restarted.evaluateResourceTraffic(a,vm,false,"tcp",443,"10.0.0.2").value());
        QVERIFY(!restarted.evaluateResourceTraffic(a,neighbor,false,"tcp",443,"10.0.0.2").value());
        QVERIFY(restarted.evaluateResourceTraffic(a,vm,true,"tcp",443,"10.0.0.2").value());
        QVERIFY(restarted.evaluateResourceTraffic(a,vm,false,"tcp",443,"10.0.0.2").value());
        SecurityGroupRule stateless;
        stateless.protocol="tcp"; stateless.portFrom=443; stateless.portTo=443;
        stateless.cidr="10.0.0.0/24"; stateless.stateful=false;
        QVERIFY(restarted.configureSecurityGroup(a,group,{stateless}));
        QVERIFY(!restarted.evaluateResourceTraffic(a,vm,false,"tcp",443,"10.0.0.2").value());
        QVERIFY(restarted.evaluateResourceTraffic(a,vm,true,"tcp",443,"10.0.0.2").value());
        QVERIFY(!restarted.evaluateResourceTraffic(a,vm,false,"tcp",443,"10.0.0.2").value());
        QVERIFY(restarted.configureSecurityGroup(a,group,{}));
        QVERIFY(!restarted.evaluateResourceTraffic(a,vm,true,"tcp",443,"10.0.0.2").value());
    }
    void corruptedRulesFailClosed() {
        QTemporaryDir dir;
        ManualSimClock clock(1000);
        SeededIdGenerator ids(984);
        AuthContext a;
        a.tenant=makeId<TenantId>(ids); a.actor=makeId<UserId>(ids);
        a.level=AuthenticationLevel::Signed;
        api::RealCloudEngine engine(dir.filePath("engine.sqlite"),clock,ids,nullptr,nullptr,nullptr);
        ResourceSpec spec; spec.kind=ResourceKind::SecurityGroup;
        spec.name="corrupt"; spec.desired=DesiredState::Present;
        auto created=engine.createResource(a,spec,"group");
        QVERIFY(created);
        SecurityGroupRule rule;
        rule.protocol="tcp"; rule.portFrom=443; rule.portTo=443; rule.cidr="10.0.0.0/24";
        QVERIFY(engine.configureSecurityGroup(a,created.value(),{rule}));
        QVERIFY(engine.evaluateSecurityGroup(a,created.value(),true,"tcp",443,"10.0.0.2").value());
        auto database=f1::EngineDatabase::open(dir.filePath("engine.sqlite"));
        QVERIFY(database);
        for(const auto* sql:{
            "UPDATE security_group_rules SET stateful=2",
            "UPDATE security_group_rules SET stateful=1,ingress=2",
            "UPDATE security_group_rules SET ingress=1,protocol='unknown'",
            "UPDATE security_group_rules SET protocol='tcp',cidr='invalid'",
            "UPDATE security_group_rules SET cidr='10.0.0.0/24',port_from=444,port_to=443",
            "UPDATE security_group_rules SET port_from=443,ingress=1.5"}) {
            QVERIFY(database.value().execute(QString::fromLatin1(sql)));
            QCOMPARE(engine.evaluateSecurityGroup(a,created.value(),false,"tcp",443,"10.0.0.2").code(),
                     ErrorCode::StorageFailure);
        }
    }
    void placementUsesRealScheduler() {
        QTemporaryDir dir;
        ManualSimClock clock(1000);
        SeededIdGenerator ids(983);
        AuthContext a;
        a.tenant=makeId<TenantId>(ids); a.actor=makeId<UserId>(ids);
        a.level=AuthenticationLevel::Signed;
        api::RealCloudEngine engine(dir.filePath("engine.sqlite"),clock,ids,nullptr,nullptr,nullptr);
        QVERIFY(engine.seedDemoTenant(a.tenant,"a"));
        ResourceId reference;
        const auto resources=engine.listResources(a,{});
        QVERIFY(resources);
        for(const auto& row:resources.value())
            if(row.kind==ResourceKind::VirtualMachine) reference=row.id;
        QVERIFY(reference.isValid());
        const auto host=engine.getResource(a,reference).value().host;
        QVERIFY(host.has_value());
        PlacementRequest request;
        request.tenant=a.tenant; request.required={100,64,0};
        request.affinity={reference}; request.priority=1000;
        auto preview=engine.previewPlacement(a,request);
        QVERIFY(preview); QVERIFY(preview.value().placed); QCOMPARE(preview.value().host,host);
        ResourceSpec spec; spec.name="affinity"; spec.kind=ResourceKind::VirtualMachine;
        spec.desired=DesiredState::Running; spec.image="v1";
        spec.requested=request.required; spec.affinity={reference}; spec.priority=1000;
        const auto created=engine.createResource(a,spec,"affinity");
        QVERIFY(created);
        QCOMPARE(engine.getResource(a,created.value()).value().host,host);
        request.affinity.clear(); request.antiAffinity={reference};
        preview=engine.previewPlacement(a,request);
        QVERIFY(preview); QVERIFY(preview.value().placed); QVERIFY(preview.value().host!=host);
        spec.affinity.clear(); spec.antiAffinity={reference}; spec.name="anti";
        const auto anti=engine.createResource(a,spec,"anti");
        QVERIFY(anti); QVERIFY(engine.getResource(a,anti.value()).value().host!=host);
        request.affinity={reference};
        QCOMPARE(engine.previewPlacement(a,request).code(),ErrorCode::InvalidArgument);
        request.affinity.clear(); request.priority=1001;
        QCOMPARE(engine.previewPlacement(a,request).code(),ErrorCode::InvalidArgument);
        spec.priority=-1001;
        QCOMPARE(engine.createResource(a,spec,"bad-priority").code(),ErrorCode::InvalidArgument);
        AuthContext b=a; b.tenant=makeId<TenantId>(ids);
        request.tenant=b.tenant; request.priority=0;
        QCOMPARE(engine.previewPlacement(b,request).code(),ErrorCode::NotFound);
    }
};
QTEST_GUILESS_MAIN(DemoBoundaries)
#include "test_demo_boundaries.moc"
