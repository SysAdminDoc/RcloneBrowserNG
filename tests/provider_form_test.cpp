#include "provider_form.h"

#include <QtTest>

namespace {

// Trimmed from the config/providers answer of rclone v1.76.1: six backends
// and some of their options, with each help cut to its first line. Names,
// types, flags, defaults, examples and provider lists are as rclone sent
// them, except ftp's user default, which is the account rclone runs as.
const char kProviders[] = R"JSON({"providers": [
 {"Name":"ftp","Prefix":"ftp","Description":"FTP","Hide":false,"Options":[
  {"Name":"host","Help":"FTP host to connect to.","Hide":0,"Required":true,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":true,"DefaultStr":"","Type":"string"},
  {"Name":"user","Help":"FTP username.","Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":true,"DefaultStr":"","Type":"string"},
  {"Name":"port","Help":"FTP port number.","Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"21","Type":"int"},
  {"Name":"pass","Help":"FTP password.","Hide":0,"Required":false,"IsPassword":true,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"},
  {"Name":"tls","Help":"Use Implicit FTPS (FTP over TLS).","Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"false","Type":"bool"}
 ]},
 {"Name":"azureblob","Prefix":"azureblob","Description":"Microsoft Azure Blob Storage","Hide":false,"Options":[
  {"Name":"delete_snapshots","Help":"Set to specify how to deal with snapshots on blob deletion.","Examples":[{"Value":"","Help":"By default, the delete operation fails if a blob has snapshots"},{"Value":"include","Help":"Specify 'include' to remove the root blob and all its snapshots"},{"Value":"only","Help":"Specify 'only' to remove only the snapshots but keep the root blob."}],"Hide":0,"Required":false,"IsPassword":false,"Advanced":true,"Exclusive":true,"Sensitive":false,"DefaultStr":"","Type":"string"}
 ]},
 {"Name":"alias","Prefix":"alias","Description":"Alias for an existing remote","Hide":false,"Options":[
  {"Name":"remote","Help":"Remote or path to alias.","Hide":0,"Required":true,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"},
  {"Name":"description","Help":"Description of the remote.","Hide":0,"Required":false,"IsPassword":false,"Advanced":true,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"}
 ]},
 {"Name":"sftp","Prefix":"sftp","Description":"SSH/SFTP","Hide":false,"Options":[
  {"Name":"host","Help":"SSH host to connect to.","Hide":0,"Required":true,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":true,"DefaultStr":"","Type":"string"},
  {"Name":"port","Help":"SSH port number.","Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"22","Type":"int"},
  {"Name":"pass","Help":"SSH password, leave blank to use ssh-agent.","Hide":0,"Required":false,"IsPassword":true,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"},
  {"Name":"key_file_pass","Help":"The passphrase to decrypt the PEM-encoded private key file.","Hide":0,"Required":false,"IsPassword":true,"Advanced":false,"Exclusive":false,"Sensitive":true,"DefaultStr":"","Type":"string"},
  {"Name":"ask_password","Help":"Allow asking for SFTP password when needed.","Hide":0,"Required":false,"IsPassword":false,"Advanced":true,"Exclusive":false,"Sensitive":false,"DefaultStr":"false","Type":"bool"}
 ]},
 {"Name":"crypt","Prefix":"crypt","Description":"Encrypt/Decrypt a remote","Hide":false,"Options":[
  {"Name":"remote","Help":"Remote to encrypt/decrypt.","Hide":0,"Required":true,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"},
  {"Name":"filename_encryption","Help":"How to encrypt the filenames.","Examples":[{"Value":"standard","Help":"Encrypt the filenames."},{"Value":"obfuscate","Help":"Very simple filename obfuscation."},{"Value":"off","Help":"Don't encrypt the file names."}],"Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"standard","Type":"string"},
  {"Name":"directory_name_encryption","Help":"Option to either encrypt directory names or leave them intact.","Examples":[{"Value":"true","Help":"Encrypt directory names."},{"Value":"false","Help":"Don't encrypt directory names, leave them intact."}],"Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"true","Type":"bool"},
  {"Name":"password","Help":"Password or pass phrase for encryption.","Hide":0,"Required":true,"IsPassword":true,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"},
  {"Name":"password2","Help":"Password or pass phrase for salt.","Hide":0,"Required":false,"IsPassword":true,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"},
  {"Name":"server_side_across_configs","Help":"Deprecated: use --server-side-across-configs instead.","Hide":0,"Required":false,"IsPassword":false,"Advanced":true,"Exclusive":false,"Sensitive":false,"DefaultStr":"false","Type":"bool"},
  {"Name":"pass_bad_blocks","Help":"If set this will pass bad blocks through as all 0.","Hide":0,"Required":false,"IsPassword":false,"Advanced":true,"Exclusive":false,"Sensitive":false,"DefaultStr":"false","Type":"bool"}
 ]},
 {"Name":"s3","Prefix":"s3","Description":"Amazon S3 Compliant Storage Providers including AWS, Alibaba, ArvanCloud, Autonomys, BizflyCloud, Cellar, Ceph, ChinaMobile, Cloudflare, Cubbit, DigitalOcean, Dreamhost, Exaba, Fastly, FileLu, FlashBlade, GCS, HCP, Hetzner, HuaweiOBS, IBMCOS, IDrive, ImpossibleCloud, Infomaniak, Intercolo, IONOS, Leviia, Liara, Linode, LyveCloud, Magalu, Mega, Minio, Neon, Netease, Outscale, OVHcloud, Petabox, Qiniu, Rabata, RackCorp, Rclone, RelAix, Scaleway, Scality, SeaweedFS, Selectel, Servercore, SpectraLogic, Storj, Synology, TencentCOS, US3, Wasabi, Zadara, Zata, ZeroServices, Other","Hide":false,"Options":[
  {"Name":"provider","Help":"Choose your S3 provider.","Examples":[{"Value":"AWS","Help":"Amazon Web Services (AWS) S3"},{"Value":"IBMCOS","Help":"IBM COS S3"},{"Value":"Minio","Help":"Minio Object Storage"},{"Value":"Other","Help":"Any other S3 compatible provider"}],"Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"},
  {"Name":"env_auth","Help":"Get AWS credentials from runtime (environment variables or EC2/ECS meta data if no env vars).","Examples":[{"Value":"false","Help":"Enter AWS credentials in the next step."},{"Value":"true","Help":"Get AWS credentials from the environment (env vars or IAM)."}],"Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"false","Type":"bool"},
  {"Name":"access_key_id","Help":"AWS Access Key ID.","Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":true,"DefaultStr":"","Type":"string"},
  {"Name":"secret_access_key","Help":"AWS Secret Access Key (password).","Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":true,"DefaultStr":"","Type":"string"},
  {"Name":"region","Help":"Region to connect to.","Provider":"AWS,BizflyCloud,Ceph,Cloudflare,Cubbit,DigitalOcean,Dreamhost,Exaba,Fastly,FileLu,GCS,HCP,Hetzner,HuaweiOBS,IBMCOS,ImpossibleCloud,Infomaniak,Intercolo,IONOS,Leviia,LyveCloud,Minio,Neon,Netease,Outscale,OVHcloud,Petabox,Qiniu,Rabata,RackCorp,Scaleway,Scality,SeaweedFS,Selectel,Servercore,Synology,Wasabi,Zadara,Zata,ZeroServices,Other","Examples":[{"Value":"us-east-1","Help":"The default endpoint - a good choice if you are unsure.","Provider":"AWS"},{"Value":"","Help":"Use this if unsure.","Provider":"Ceph,DigitalOcean,Dreamhost,Exaba,GCS,HCP,IBMCOS,Leviia,LyveCloud,Minio,Netease,Scality,SeaweedFS,Wasabi,Other"},{"Value":"us-east-1","Help":"US East 1","Provider":"Fastly"},{"Value":"us-east-1","Help":"New York, USA","Provider":"ImpossibleCloud"},{"Value":"us-east-1","Help":"Default region for compatibility.","Provider":"Infomaniak"},{"Value":"us-east-1","Help":"US East (N. Virginia)","Provider":"Neon,Petabox,Rabata"}],"Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"},
  {"Name":"endpoint","Help":"Endpoint for S3 API.","Provider":"AWS,Alibaba,ArvanCloud,Autonomys,BizflyCloud,Cellar,Ceph,ChinaMobile,Cloudflare,Cubbit,DigitalOcean,Dreamhost,Exaba,Fastly,FileLu,FlashBlade,GCS,HCP,Hetzner,HuaweiOBS,IBMCOS,ImpossibleCloud,Infomaniak,Intercolo,IONOS,Leviia,Liara,Linode,LyveCloud,Magalu,Mega,Minio,Neon,Netease,Outscale,OVHcloud,Petabox,Qiniu,Rabata,RackCorp,Rclone,RelAix,Scaleway,Scality,SeaweedFS,Selectel,Servercore,SpectraLogic,Storj,Synology,TencentCOS,US3,Wasabi,Zadara,Zata,ZeroServices,Other","Examples":[{"Value":"s3.us.cloud-object-storage.appdomain.cloud","Help":"US Cross Region Endpoint","Provider":"IBMCOS"}],"Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":false,"DefaultStr":"","Type":"string"},
  {"Name":"ibm_api_key","Help":"IBM API Key to be used to obtain IAM token","Provider":"IBMCOS","Hide":0,"Required":false,"IsPassword":false,"Advanced":false,"Exclusive":false,"Sensitive":true,"DefaultStr":"","Type":"string"}
 ]}
]})JSON";

RemoteProvider providerNamed(const QString &prefix) {
  QString error;
  const QVector<RemoteProvider> all =
      ParseRemoteProviders(QByteArray(kProviders), &error);
  for (const RemoteProvider &provider : all) {
    if (provider.prefix == prefix) {
      return provider;
    }
  }
  return RemoteProvider();
}

// Every message logged while a test's handler is in place.
QStringList *gLogged = nullptr;

template <typename T> T *fieldOf(const ProviderForm &form, const char *name) {
  return qobject_cast<T *>(form.field(QString::fromLatin1(name)));
}

// Which tab of the form a field sits on.
int tabOf(const ProviderForm &form, const char *name) {
  auto *tabs = form.findChild<QTabWidget *>("providerTabs");
  for (int i = 0; tabs != nullptr && i < tabs->count(); i++) {
    if (tabs->widget(i)->isAncestorOf(form.field(QString::fromLatin1(name)))) {
      return i;
    }
  }
  return -1;
}

} // namespace

class ProviderFormTest : public QObject {
  Q_OBJECT

private slots:
  // fs/backend_config.go's MatchProvider.
  void matchesProvidersTheWayRcloneDoes() {
    QVERIFY(MatchesProvider("", "AWS"));
    QVERIFY(MatchesProvider("AWS,Minio", ""));
    QVERIFY(MatchesProvider("AWS,Minio", "Minio"));
    QVERIFY(!MatchesProvider("AWS,Minio", "Ceph"));
    QVERIFY(!MatchesProvider("AWS,Minio", "aws"));
    QVERIFY(!MatchesProvider("!AWS,Minio", "AWS"));
    QVERIFY(MatchesProvider("!AWS,Minio", "Ceph"));
  }

  void buildsEachBackendsFormFromItsOptions() {
    const RemoteProvider sftp = providerNamed("sftp");
    QCOMPARE(sftp.options.size(), 5);
    ProviderForm sftpForm(sftp);
    // A Sensitive value and a password are masked, the rest are not.
    QCOMPARE(fieldOf<QLineEdit>(sftpForm, "host")->echoMode(),
             QLineEdit::Password);
    QCOMPARE(fieldOf<QLineEdit>(sftpForm, "pass")->echoMode(),
             QLineEdit::Password);
    QCOMPARE(fieldOf<QLineEdit>(sftpForm, "key_file_pass")->echoMode(),
             QLineEdit::Password);
    QCOMPARE(fieldOf<QLineEdit>(sftpForm, "port")->echoMode(),
             QLineEdit::Normal);
    QCOMPARE(fieldOf<QLineEdit>(sftpForm, "port")->placeholderText(),
             QStringLiteral("22"));
    QVERIFY(fieldOf<QCheckBox>(sftpForm, "ask_password") != nullptr);
    QCOMPARE(tabOf(sftpForm, "host"), 0);
    QCOMPARE(tabOf(sftpForm, "ask_password"), 1);
    QCOMPARE(sftpForm.missingRequired(), QStringLiteral("host"));
    fieldOf<QLineEdit>(sftpForm, "host")->setText("nas.local");
    fieldOf<QLineEdit>(sftpForm, "pass")->setText(" two words ");
    fieldOf<QCheckBox>(sftpForm, "ask_password")->setChecked(true);
    QVERIFY(sftpForm.missingRequired().isEmpty());
    // Untouched defaults stay out, and a password keeps its spaces.
    QCOMPARE(sftpForm.parameters(),
             (QJsonObject{{"host", "nas.local"},
                          {"pass", " two words "},
                          {"ask_password", "true"}}));

    ProviderForm cryptForm(providerNamed("crypt"));
    auto *names = fieldOf<QComboBox>(cryptForm, "filename_encryption");
    QVERIFY(names != nullptr);
    QVERIFY(names->isEditable());
    QCOMPARE(names->currentText(), QStringLiteral("standard"));
    auto *folders = fieldOf<QCheckBox>(cryptForm, "directory_name_encryption");
    QVERIFY(folders->isChecked());
    fieldOf<QLineEdit>(cryptForm, "remote")->setText("nas:vault");
    fieldOf<QLineEdit>(cryptForm, "password")->setText("secret");
    QCOMPARE(cryptForm.parameters(),
             (QJsonObject{{"remote", "nas:vault"}, {"password", "secret"}}));
    names->setCurrentIndex(names->findData("off"));
    folders->setChecked(false);
    QCOMPARE(cryptForm.parameters().value("filename_encryption").toString(),
             QStringLiteral("off"));
    QCOMPARE(
        cryptForm.parameters().value("directory_name_encryption").toString(),
        QStringLiteral("false"));

    // Exclusive: only the examples can be picked.
    ProviderForm azureForm(providerNamed("azureblob"));
    auto *snapshots = fieldOf<QComboBox>(azureForm, "delete_snapshots");
    QVERIFY(snapshots != nullptr);
    QVERIFY(!snapshots->isEditable());
    QCOMPARE(snapshots->count(), 3);
    QCOMPARE(tabOf(azureForm, "delete_snapshots"), 1);
    QVERIFY(azureForm.parameters().isEmpty());
    snapshots->setCurrentIndex(snapshots->findData("only"));
    QCOMPARE(azureForm.parameters(),
             (QJsonObject{{"delete_snapshots", "only"}}));
  }

  // Each of these was made by one config/create call on rclone 1.76.1.
  void opensTheFormForTheNewTypes() {
    for (const char *prefix : {"azureblob", "b2", "ftp", "http", "smb"}) {
      QVERIFY2(ProviderFormSupported(QString::fromLatin1(prefix)), prefix);
    }
    QVERIFY(!ProviderFormSupported("jottacloud"));
    QVERIFY(!ProviderFormSupported("mailru"));

    ProviderForm form(providerNamed("ftp"));
    QCOMPARE(form.missingRequired(), QStringLiteral("host"));
    auto *host = fieldOf<QLineEdit>(form, "host");
    auto *pass = fieldOf<QLineEdit>(form, "pass");
    QCOMPARE(host->echoMode(), QLineEdit::Password);
    QCOMPARE(pass->echoMode(), QLineEdit::Password);
    QCOMPARE(fieldOf<QLineEdit>(form, "port")->placeholderText(),
             QStringLiteral("21"));
    QVERIFY(fieldOf<QCheckBox>(form, "tls") != nullptr);

    // rclone marks the host Sensitive, so the masked fields can be shown.
    auto *reveal = form.findChild<QCheckBox *>("showHiddenValues");
    QVERIFY(reveal != nullptr);
    reveal->setChecked(true);
    QCOMPARE(host->echoMode(), QLineEdit::Normal);
    QCOMPARE(pass->echoMode(), QLineEdit::Normal);
    QCOMPARE(fieldOf<QLineEdit>(form, "port")->echoMode(), QLineEdit::Normal);
    // A shown password still keeps its spaces, and a host doesn't.
    host->setText(" nas.local ");
    pass->setText(" two words ");
    QCOMPARE(form.parameters(), (QJsonObject{{"host", "nas.local"},
                                             {"pass", " two words "}}));
    reveal->setChecked(false);
    QCOMPARE(host->echoMode(), QLineEdit::Password);
    QCOMPARE(pass->echoMode(), QLineEdit::Password);

    // rclone after 1.76 marks options that run a program (sftp's ssh) and
    // refuses them over config/create. 1.76.1 marks none.
    QString error;
    const QVector<RemoteProvider> marked = ParseRemoteProviders(
        QByteArray(R"({"providers":[{"Name":"sftp","Prefix":"sftp","Options":[
          {"Name":"host","Type":"string","Required":true},
          {"Name":"ssh","Type":"SpaceSepList","Exec":true}]}]})"),
        &error);
    QCOMPARE(marked.size(), 1);
    QVERIFY(marked.first().options.at(1).exec);
    ProviderForm execForm(marked.first());
    QVERIFY(execForm.field("host") != nullptr);
    QVERIFY(execForm.field("ssh") == nullptr);
  }

  // The backends on rclone's shared sign-in steps, measured on 1.76.1: each
  // starts with the browser question (Google Photos with the shared client
  // ID warning first), and No then asks for a pasted token or code.
  void opensTheFormForTheSignInTypes() {
    for (const char *prefix :
         {"drive", "onedrive", "dropbox", "box", "pcloud", "gphotos",
          "hidrive", "huaweidrive", "kdrive", "premiumizeme", "putio",
          "sharefile", "yandex", "gcs", "zoho"}) {
      QVERIFY2(ProviderFormSupported(QString::fromLatin1(prefix)), prefix);
    }
    // Zoho's setup ends at "no region set" without one, though rclone
    // doesn't mark it Required.
    QString error;
    const QVector<RemoteProvider> zoho = ParseRemoteProviders(
        QByteArray(R"({"providers":[{"Name":"zoho","Prefix":"zoho","Options":[
          {"Name":"client_id","Type":"string","Sensitive":true},
          {"Name":"region","Type":"string","Examples":[
            {"Value":"com","Help":"United states / Global"},
            {"Value":"eu","Help":"Europe"}]}]}]})"),
        &error);
    QCOMPARE(zoho.size(), 1);
    ProviderForm form(zoho.first());
    QCOMPARE(form.missingRequired(), QStringLiteral("region"));
    auto *region = fieldOf<QComboBox>(form, "region");
    region->setCurrentIndex(region->findData("eu"));
    QCOMPARE(form.missingRequired(), QString());
  }

  // The command under the form, the line showing it and what Copy puts on
  // the clipboard never hold a password or a Sensitive value, and nothing
  // the form logs does either.
  void theCommandLeavesSecretsOut() {
    QStringList logged;
    gLogged = &logged;
    const QtMessageHandler previous = qInstallMessageHandler(
        [](QtMsgType, const QMessageLogContext &, const QString &message) {
          if (gLogged != nullptr) {
            gLogged->append(message);
          }
        });
    const auto restore = qScopeGuard([previous]() {
      qInstallMessageHandler(previous);
      gLogged = nullptr;
    });
    const QStringList secrets{"nas.example.net", "hunter2", "pem-passphrase",
                              "AKIDEXAMPLE", "wJalrXUtnFEMI"};

    ProviderForm form(providerNamed("sftp"));
    form.setRemoteName("my nas");
    form.setRcloneCommand({"C:/Program Files/rclone/rclone.exe", "--config",
                           "C:/conf/rclone.conf"});
    fieldOf<QLineEdit>(form, "host")->setText("nas.example.net");
    fieldOf<QLineEdit>(form, "port")->setText("2222");
    fieldOf<QLineEdit>(form, "pass")->setText("hunter2 too");
    fieldOf<QLineEdit>(form, "key_file_pass")->setText("pem-passphrase");
    // Shown values stay out as well.
    form.findChild<QCheckBox *>("showHiddenValues")->setChecked(true);

    const QString command = form.command();
    for (const QString &secret : secrets) {
      QVERIFY2(!command.contains(secret), qPrintable(command));
    }
    QVERIFY2(command.contains("config create"), qPrintable(command));
    QVERIFY2(command.contains("sftp"), qPrintable(command));
    QVERIFY2(command.contains("rclone.conf"), qPrintable(command));
    QVERIFY2(command.contains("port=2222"), qPrintable(command));
    QVERIFY2(command.contains("host=<host>"), qPrintable(command));
    QVERIFY2(command.contains("pass=<pass>"), qPrintable(command));
    QVERIFY2(command.contains("key_file_pass=<key_file_pass>"),
             qPrintable(command));
    QVERIFY2(command.contains("--obscure"), qPrintable(command));
    QCOMPARE(form.findChild<QLineEdit *>("configCommand")->text(), command);

    QGuiApplication::clipboard()->clear();
    form.findChild<QToolButton *>("copyConfigCommand")->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), command);

    // S3's keys are Sensitive rather than passwords: placeholders, and
    // nothing for rclone to obscure.
    ProviderForm s3(providerNamed("s3"));
    s3.setRemoteName("bucket");
    auto *provider = fieldOf<QComboBox>(s3, "provider");
    provider->setCurrentIndex(provider->findData("Minio"));
    fieldOf<QLineEdit>(s3, "access_key_id")->setText("AKIDEXAMPLE");
    fieldOf<QLineEdit>(s3, "secret_access_key")->setText("wJalrXUtnFEMI");
    const QString s3Command = s3.command();
    for (const QString &secret : secrets) {
      QVERIFY2(!s3Command.contains(secret), qPrintable(s3Command));
    }
    QVERIFY2(s3Command.contains("provider=Minio"), qPrintable(s3Command));
    QVERIFY2(s3Command.contains("secret_access_key=<secret_access_key>"),
             qPrintable(s3Command));
    QVERIFY2(!s3Command.contains("--obscure"), qPrintable(s3Command));
    s3.findChild<QToolButton *>("copyConfigCommand")->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), s3Command);

    for (const QString &line : std::as_const(logged)) {
      for (const QString &secret : secrets) {
        QVERIFY2(!line.contains(secret), qPrintable(line));
      }
    }
  }

  // The questions are the Options rclone 1.76.1 answered with while setting
  // up a Drive remote, help cut to its first line.
  void asksRclonesQuestionsOneAtATime() {
    auto optionFrom = [](const char *json) {
      return ParseProviderOption(
          QJsonDocument::fromJson(QByteArray(json)).object());
    };
    RemoteQuestion question;

    question.setQuestion(
        optionFrom(R"({"Name":"config_is_local","Help":"Use web browser to automatically authenticate rclone with remote?\n * Say Y if the machine running rclone has a web browser you can use","Type":"bool","Default":true,"DefaultStr":"true","Exclusive":true,"Required":false,"IsPassword":false,"Sensitive":false,"Hide":0,
          "Examples":[{"Help":"Yes","Value":"true"},{"Help":"No","Value":"false"}]})"),
        QString());
    QVERIFY(question.hasQuestion());
    QVERIFY(question.asksForBrowserSignIn());
    auto *yesNo = qobject_cast<QComboBox *>(question.field());
    QVERIFY(yesNo != nullptr);
    QVERIFY(!yesNo->isEditable());
    QCOMPARE(yesNo->currentText(), QStringLiteral("Yes"));
    QCOMPARE(question.answer(), QStringLiteral("true"));
    yesNo->setCurrentIndex(yesNo->findText("No"));
    QCOMPARE(question.answer(), QStringLiteral("false"));
    QVERIFY(!question.missing());
    QVERIFY(question.findChild<QLabel *>("questionText")
                ->text()
                .startsWith("Use web browser"));

    question.setQuestion(
        optionFrom(R"({"Name":"client_secret","Help":"Google Application Client Secret","Type":"string","Default":"","DefaultStr":"","Required":true,"Sensitive":true,"IsPassword":false,"Exclusive":false,"Hide":0})"),
        QString());
    QVERIFY(!question.asksForBrowserSignIn());
    auto *secret = qobject_cast<QLineEdit *>(question.field());
    QVERIFY(secret != nullptr);
    QCOMPARE(secret->echoMode(), QLineEdit::Password);
    QVERIFY(question.missing());
    secret->setText(" s3cr3t ");
    QVERIFY(!question.missing());
    QCOMPARE(question.answer(), QStringLiteral("s3cr3t"));
    QVERIFY(!question.isPassword());

    // ConfigPassword's shape: the answer keeps its spaces, and the caller
    // has it obscured.
    question.setQuestion(
        optionFrom(R"({"Name":"pass","Help":"Password.","Type":"string","DefaultStr":"","Required":false,"IsPassword":true,"Sensitive":false,"Exclusive":false,"Hide":0})"),
        QString());
    QVERIFY(question.isPassword());
    qobject_cast<QLineEdit *>(question.field())->setText(" two words ");
    QCOMPARE(question.answer(), QStringLiteral(" two words "));

    // A step can bring a note and no question.
    question.setQuestion(ProviderOption(),
                         "Couldn't decode response - try again");
    QVERIFY(!question.hasQuestion());
    QVERIFY(!question.missing());
    QCOMPARE(question.answer(), QString());
    QVERIFY(!question.findChild<QLabel *>("questionNote")->isHidden());
  }

  // On a remote rclone the sign-in is a pasted token. rclone 1.76.1 answers
  // a paste it can't decode with a note alone and the same state, so the
  // token question stays up under the note. The command row hides there,
  // since it would run on this computer's config.
  void asksForTheTokenAgainAfterABadPaste() {
    // Not a raw string: CMake's moc scan miscounts its escaped quotes.
    const ProviderOption token = ParseProviderOption(QJsonObject{
        {"Name", "config_token"},
        {"Help", "Execute the following on the machine with the web browser "
                 "(same rclone\nversion recommended):\n\n\trclone authorize "
                 "\"drive\"\n\nThen paste the result.\n"},
        {"Type", "string"},
        {"Default", ""},
        {"DefaultStr", ""},
        {"Required", true},
        {"Sensitive", true},
        {"IsPassword", false},
        {"Exclusive", false},
        {"Hide", 0}});
    const QString state = "*oauth-authorize,teamdrive,oauth,";
    RemoteQuestion question;
    question.setStep(token, QString(), state);
    QVERIFY(question.asksForPastedSignIn());
    QVERIFY(!question.asksForBrowserSignIn());
    QVERIFY(question.missing());
    QCOMPARE(qobject_cast<QLineEdit *>(question.field())->echoMode(),
             QLineEdit::Password);

    question.setStep(ProviderOption(), "Couldn't decode response - try again",
                     state);
    QVERIFY(question.asksForPastedSignIn());
    QVERIFY(question.field() != nullptr);
    QCOMPARE(question.field()->objectName(), QStringLiteral("config_token"));
    QVERIFY(!question.findChild<QLabel *>("questionNote")->isHidden());
    QVERIFY(question.findChild<QLabel *>("questionText")
                ->text()
                .contains("rclone authorize"));

    // A note at a new state is just a note.
    question.setStep(ProviderOption(), "Done.", "other");
    QVERIFY(!question.hasQuestion());
    QVERIFY(question.field() == nullptr);

    ProviderForm form(providerNamed("s3"));
    form.show();
    auto *command = form.findChild<QLineEdit *>("configCommand");
    QVERIFY(command->isVisible());
    form.setCommandShown(false);
    QVERIFY(!command->isVisible());
  }

  // S3's options and examples follow the provider picked.
  void showsOnlyThePickedProvidersOptions() {
    ProviderForm form(providerNamed("s3"));
    auto *provider = fieldOf<QComboBox>(form, "provider");
    QVERIFY(provider != nullptr);
    QCOMPARE(fieldOf<QLineEdit>(form, "secret_access_key")->echoMode(),
             QLineEdit::Password);
    QVERIFY(!form.field("ibm_api_key")->isHidden());

    provider->setCurrentIndex(provider->findData("AWS"));
    QVERIFY(form.field("ibm_api_key")->isHidden());
    QVERIFY(!form.field("region")->isHidden());
    auto *region = fieldOf<QComboBox>(form, "region");
    QCOMPARE(region->count(), 1);
    QCOMPARE(region->itemData(0).toString(), QStringLiteral("us-east-1"));
    fieldOf<QLineEdit>(form, "ibm_api_key")->setText("typed while hidden");
    QCOMPARE(form.parameters(), (QJsonObject{{"provider", "AWS"}}));

    provider->setCurrentIndex(provider->findData("IBMCOS"));
    QVERIFY(!form.field("ibm_api_key")->isHidden());
    auto *endpoint = fieldOf<QComboBox>(form, "endpoint");
    QCOMPARE(endpoint->count(), 1);
    QCOMPARE(region->count(), 1);
    QCOMPARE(region->itemData(0).toString(), QString());
    QCOMPARE(form.parameters().value("ibm_api_key").toString(),
             QStringLiteral("typed while hidden"));
  }
};

QTEST_MAIN(ProviderFormTest)
#include "provider_form_test.moc"
