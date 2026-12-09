/**
 * Shared ExtendScript //@include / #include bundler & strict AE CC 2020 ES3 checker for Node.js tests.
 */
const fs = require('fs');
const path = require('path');

function loadBundledExtendScript(entryFilePath) {
    const visited = new Set();
    const loadedFiles = [];

    function expand(filePath) {
        const absPath = path.resolve(filePath);
        if (visited.has(absPath)) return '';
        visited.add(absPath);
        loadedFiles.push(absPath);

        const raw = fs.readFileSync(absPath, 'utf8');
        const dir = path.dirname(absPath);
        const lines = raw.split(/\r?\n/);
        const out = [];

        for (let i = 0; i < lines.length; i++) {
            const line = lines[i];
            const incMatch = line.match(/^\s*(?:\/\/@include|#include)\s+"([^"]+)"\s*;?\s*$/);
            if (incMatch) {
                const target = path.resolve(dir, incMatch[1]);
                if (!fs.existsSync(target)) {
                    throw new Error(`Missing ExtendScript include "${incMatch[1]}" referenced from ${absPath}:${i + 1}`);
                }
                out.push(`/* === BEGIN INCLUDE: ${incMatch[1]} === */`);
                out.push(expand(target));
                out.push(`/* === END INCLUDE: ${incMatch[1]} === */`);
            } else {
                out.push(line);
            }
        }
        return out.join('\n');
    }

    const code = expand(entryFilePath);
    return { code, loadedFiles };
}

/**
 * Strip string literals and comments to check strict ES3 syntax violations across all modules.
 */
function assertStrictEs3AndCleanPaths(loadedFiles) {
    for (const f of loadedFiles) {
        const src = fs.readFileSync(f, 'utf8');
        const rel = path.basename(f);

        // Zero hardcoded developer workspace paths
        if (src.includes('D:/all my code') || src.includes('D:\\\\all my code') || src.includes('C:/Users/istiy')) {
            throw new Error(`Hardcoded developer workspace path found in ${rel}`);
        }

        // Strict 7-bit ASCII source bytes (Windows AE 2020 decodes non-BOM .jsx/.jsxinc as CP1252)
        const nonAsciiMatch = src.match(/[^\x00-\x7F]/);
        if (nonAsciiMatch) {
            const idx = src.indexOf(nonAsciiMatch[0]);
            const lineNum = src.slice(0, idx).split(/\r?\n/).length;
            throw new Error(`Non-ASCII byte (U+${nonAsciiMatch[0].charCodeAt(0).toString(16).toUpperCase()}) in ${rel}:${lineNum} - use pure ASCII or \\uXXXX escapes`);
        }

        // Remove comments & string literals for ES6+ keyword scanning
        const stripped = src
            .replace(/\/\*[\s\S]*?\*\//g, ' ')
            .replace(/\/\/[^\n]*/g, ' ')
            .replace(/"(?:\\.|[^"\\])*"/g, '""')
            .replace(/'(?:\\.|[^'\\])*'/g, "''");

        const forbiddenPatterns = [
            { name: 'let/const declaration', re: /\b(?:let|const)\s+[A-Za-z_$]/ },
            { name: 'arrow function (=>)', re: /=>/ },
            { name: 'template literal (`)', re: /`/ },
            { name: 'class keyword', re: /\bclass\s+[A-Za-z_$]/ },
            { name: 'Math.sign()', re: /\bMath\.sign\b/ },
            { name: 'exponentiation operator (**)', re: /\*\*/ }
        ];

        for (const pat of forbiddenPatterns) {
            if (pat.re.test(stripped)) {
                throw new Error(`AE 2020 ES3 violation in ${rel}: found ${pat.name}`);
            }
        }
    }
}

module.exports = {
    loadBundledExtendScript,
    assertStrictEs3AndCleanPaths
};
