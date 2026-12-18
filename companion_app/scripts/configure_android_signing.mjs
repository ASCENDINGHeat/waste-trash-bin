#!/usr/bin/env node
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const scriptDir = path.dirname(fileURLToPath(import.meta.url));
const androidDir = path.resolve(scriptDir, '..', 'android');
const appDir = path.join(androidDir, 'app');
const keyPropsPath = path.join(androidDir, 'key.properties');
const defaultKeystoreName = 'waste-release.jks';
const defaultKeystorePath = path.join(appDir, defaultKeystoreName);

const args = new Set(process.argv.slice(2));
const requireSigning = args.has('--require-signing');

const rawB64 = process.env.ANDROID_KEYSTORE_BASE64 || '';
const envB64 = rawB64.replace(/\s+/g, '');
const envStorePass = process.env.ANDROID_KEYSTORE_PASSWORD || '';
const envAlias = process.env.ANDROID_KEY_ALIAS || '';
const rawKeyPass = process.env.ANDROID_KEY_PASSWORD || '';
const envKeyPass = rawKeyPass || envStorePass;

function fail(message) {
  console.error(`::error::${message}`);
  process.exit(1);
}

function replaceOrFail(content, regex, replacement, description) {
  let matched = false;
  const updated = content.replace(regex, (...matchArgs) => {
    matched = true;
    return typeof replacement === 'function' ? replacement(...matchArgs) : replacement;
  });
  if (!matched) {
    fail(`Failed to patch ${description}: expected pattern not found.`);
  }
  return updated;
}

function validateBase64Keystore(b64) {
  if (!b64 || b64.length % 4 !== 0 || !/^[A-Za-z0-9+/]+={0,2}$/.test(b64)) {
    fail('ANDROID_KEYSTORE_BASE64 is not valid base64.');
  }
  const decoded = Buffer.from(b64, 'base64');
  if (decoded.length === 0) {
    fail('ANDROID_KEYSTORE_BASE64 decoded to an empty buffer.');
  }
  return decoded;
}

function ensurePluginCompileSdkAlignment() {
  const rootKtsPath = path.join(androidDir, 'build.gradle.kts');
  const rootGroovyPath = path.join(androidDir, 'build.gradle');

  if (fs.existsSync(rootKtsPath)) {
    let rootKts = fs.readFileSync(rootKtsPath, 'utf8');
    if (!rootKts.includes('wastePluginCompileSdkAlign')) {
      const ktsSnippet = [
        '',
        '// Ensure third-party Flutter Android plugins (e.g. file_picker) meet compileSdk >= 36',
        '// wastePluginCompileSdkAlign',
        'subprojects {',
        '    if (project.name != "app") {',
        '        val alignPluginCompileSdk: (Project) -> Unit = { p ->',
        '            val androidExt = p.extensions.findByName("android")',
        '            if (androidExt != null) {',
        '                val getSdk = androidExt.javaClass.methods.firstOrNull {',
        '                    it.name == "getCompileSdk" && it.parameterCount == 0',
        '                }',
        '                val currentSdk = (getSdk?.invoke(androidExt) as? Number)?.toInt() ?: 0',
        '                if (currentSdk < 36) {',
        '                    val setSdk = androidExt.javaClass.methods.firstOrNull {',
        '                        (it.name == "setCompileSdk" || it.name == "compileSdkVersion") &&',
        '                            it.parameterCount == 1 &&',
        '                            (it.parameterTypes[0].name == "int" ||',
        '                             it.parameterTypes[0].name == "java.lang.Integer")',
        '                    }',
        '                    setSdk?.invoke(androidExt, 36)',
        '                }',
        '            }',
        '        }',
        '        if (project.state.executed) {',
        '            alignPluginCompileSdk(project)',
        '        } else {',
        '            project.afterEvaluate { alignPluginCompileSdk(this) }',
        '        }',
        '    }',
        '}',
        '',
      ].join('\n');

      if (rootKts.includes('evaluationDependsOn(":app")')) {
        rootKts = replaceOrFail(
          rootKts,
          /subprojects\s*\{\s*project\.evaluationDependsOn\(":app"\)\s*\}/,
          (match) => `${ktsSnippet}\n${match}`,
          `${rootKtsPath} (evaluationDependsOn)`
        );
      } else {
        rootKts += `\n${ktsSnippet}`;
      }
      fs.writeFileSync(rootKtsPath, rootKts, 'utf8');
      console.log(`Aligned subproject plugin compileSdk >= 36 in ${rootKtsPath}`);
    }
  } else if (fs.existsSync(rootGroovyPath)) {
    let rootGroovy = fs.readFileSync(rootGroovyPath, 'utf8');
    if (!rootGroovy.includes('wastePluginCompileSdkAlign')) {
      const groovySnippet = [
        '',
        '// Ensure third-party Flutter Android plugins (e.g. file_picker) meet compileSdk >= 36',
        '// wastePluginCompileSdkAlign',
        'subprojects {',
        '    if (project.name != "app") {',
        '        def alignPluginCompileSdk = { p ->',
        '            def androidExt = p.extensions.findByName("android")',
        '            if (androidExt != null) {',
        '                def currentSdk = androidExt.hasProperty("compileSdk") ? (androidExt.compileSdk ?: 0) : 0',
        '                if (currentSdk instanceof Number && currentSdk.intValue() < 36) {',
        '                    if (androidExt.hasProperty("compileSdk")) {',
        '                        androidExt.compileSdk = 36',
        '                    } else if (androidExt.hasProperty("compileSdkVersion")) {',
        '                        androidExt.compileSdkVersion 36',
        '                    }',
        '                }',
        '            }',
        '        }',
        '        if (project.state.executed) {',
        '            alignPluginCompileSdk(project)',
        '        } else {',
        '            project.afterEvaluate { alignPluginCompileSdk(it) }',
        '        }',
        '    }',
        '}',
        '',
      ].join('\n');
      rootGroovy += `\n${groovySnippet}`;
      fs.writeFileSync(rootGroovyPath, rootGroovy, 'utf8');
      console.log(`Aligned subproject plugin compileSdk >= 36 in ${rootGroovyPath}`);
    }
  }
}

function escapePropValue(val) {
  const str = String(val);
  let out = '';
  for (let i = 0; i < str.length; i++) {
    const ch = str[i];
    const code = str.charCodeAt(i);
    if (ch === '\\') {
      out += '\\\\';
    } else if (ch === '\r') {
      out += '\\r';
    } else if (ch === '\n') {
      out += '\\n';
    } else if (ch === '\t') {
      out += '\\t';
    } else if (ch === ' ' && out.length === 0) {
      out += '\\ ';
    } else if (code < 0x20 || code > 0x7e) {
      out += `\\u${code.toString(16).padStart(4, '0')}`;
    } else {
      out += ch;
    }
  }
  return out;
}

ensurePluginCompileSdkAlignment();

const anySigningEnvSet = Boolean(envB64 || envStorePass || envAlias || rawKeyPass);
const allSigningEnvSet = Boolean(envB64 && envStorePass && envAlias && envKeyPass);

if (anySigningEnvSet && !allSigningEnvSet) {
  const missing = [];
  if (!envB64) missing.push('ANDROID_KEYSTORE_BASE64');
  if (!envStorePass) missing.push('ANDROID_KEYSTORE_PASSWORD');
  if (!envAlias) missing.push('ANDROID_KEY_ALIAS');
  fail(`Partial Android signing configuration detected. Missing: ${missing.join(', ')}`);
}

if (allSigningEnvSet) {
  const keystoreBytes = validateBase64Keystore(envB64);
  fs.mkdirSync(appDir, { recursive: true });
  fs.writeFileSync(defaultKeystorePath, keystoreBytes);
  const propsContent = [
    ['storePassword', escapePropValue(envStorePass)].join('='),
    ['keyPassword', escapePropValue(envKeyPass)].join('='),
    ['keyAlias', escapePropValue(envAlias)].join('='),
    ['storeFile', defaultKeystoreName].join('='),
    '',
  ].join('\n');
  fs.writeFileSync(keyPropsPath, propsContent, 'utf8');
  console.log(`Configured release keystore at ${defaultKeystorePath}`);
} else if (!fs.existsSync(keyPropsPath)) {
  const msg =
    'Persistent Android release keystore secrets (ANDROID_KEYSTORE_BASE64, ANDROID_KEYSTORE_PASSWORD, ANDROID_KEY_ALIAS, ANDROID_KEY_PASSWORD) are not set and android/key.properties does not exist.';
  if (requireSigning) {
    fail(`${msg} Release signing is required (--require-signing).`);
  }
  console.log(
    `::warning::${msg} Falling back to ephemeral debug signing (in-place updates across builds will fail until secrets are configured).`
  );
  process.exit(0);
}

const ktsPath = path.join(appDir, 'build.gradle.kts');
const groovyPath = path.join(appDir, 'build.gradle');

if (fs.existsSync(ktsPath)) {
  let content = fs.readFileSync(ktsPath, 'utf8');
  if (!content.includes('keystorePropertiesFile')) {
    if (!content.includes('import java.util.Properties')) {
      content = `import java.util.Properties\n\n${content}`;
    }

    const propLoader = [
      '',
      'val keystoreProperties = Properties()',
      'val keystorePropertiesFile = rootProject.file("key.properties")',
      'if (keystorePropertiesFile.exists()) {',
      '    keystorePropertiesFile.bufferedReader(Charsets.UTF_8).use { reader ->',
      '        keystoreProperties.load(reader)',
      '    }',
      '}',
      '',
    ].join('\n');

    content = replaceOrFail(
      content,
      /(plugins\s*\{[\s\S]*?\n\})/,
      `$1\n${propLoader}`,
      `${ktsPath} (plugins block)`
    );

    const signingBlock = [
      '    signingConfigs {',
      '        if (keystorePropertiesFile.exists()) {',
      '            create("release") {',
      '                keyAlias = keystoreProperties.getProperty("keyAlias")',
      '                keyPassword = keystoreProperties.getProperty("keyPassword")',
      '                storeFile = file(keystoreProperties.getProperty("storeFile"))',
      '                storePassword = keystoreProperties.getProperty("storePassword")',
      '            }',
      '        }',
      '    }',
      '',
      '    buildTypes {',
    ].join('\n');

    content = replaceOrFail(
      content,
      /\n\s*buildTypes\s*\{/,
      `\n${signingBlock}`,
      `${ktsPath} (buildTypes block)`
    );

    content = replaceOrFail(
      content,
      /(release\s*\{[\s\S]*?)signingConfig\s*=\s*signingConfigs\.getByName\("debug"\)/,
      '$1signingConfig = if (keystorePropertiesFile.exists()) signingConfigs.getByName("release") else signingConfigs.getByName("debug")',
      `${ktsPath} (release signingConfig)`
    );

    fs.writeFileSync(ktsPath, content, 'utf8');
    console.log(`Patched Kotlin Gradle signing config in ${ktsPath}`);
  } else {
    console.log(`Kotlin Gradle signing config already present in ${ktsPath}`);
  }
} else if (fs.existsSync(groovyPath)) {
  let content = fs.readFileSync(groovyPath, 'utf8');
  if (!content.includes('keystorePropertiesFile')) {
    const propLoader = [
      'def keystoreProperties = new Properties()',
      'def keystorePropertiesFile = rootProject.file("key.properties")',
      'if (keystorePropertiesFile.exists()) {',
      '    keystorePropertiesFile.withInputStream { stream ->',
      '        keystoreProperties.load(stream)',
      '    }',
      '}',
      '',
    ].join('\n');

    content = replaceOrFail(
      content,
      /(android\s*\{)/,
      `${propLoader}\n$1`,
      `${groovyPath} (android block)`
    );

    const signingBlock = [
      '    signingConfigs {',
      '        release {',
      '            if (keystorePropertiesFile.exists()) {',
      '                keyAlias keystoreProperties["keyAlias"]',
      '                keyPassword keystoreProperties["keyPassword"]',
      '                storeFile file(keystoreProperties["storeFile"])',
      '                storePassword keystoreProperties["storePassword"]',
      '            }',
      '        }',
      '    }',
      '',
      '    buildTypes {',
    ].join('\n');

    content = replaceOrFail(
      content,
      /\n\s*buildTypes\s*\{/,
      `\n${signingBlock}`,
      `${groovyPath} (buildTypes block)`
    );

    content = replaceOrFail(
      content,
      /(release\s*\{[\s\S]*?)signingConfig\s*=?\s*signingConfigs\.debug/,
      '$1signingConfig keystorePropertiesFile.exists() ? signingConfigs.release : signingConfigs.debug',
      `${groovyPath} (release signingConfig)`
    );

    fs.writeFileSync(groovyPath, content, 'utf8');
    console.log(`Patched Groovy Gradle signing config in ${groovyPath}`);
  } else {
    console.log(`Groovy Gradle signing config already present in ${groovyPath}`);
  }
} else {
  fail('Neither build.gradle.kts nor build.gradle found in android/app/');
}
