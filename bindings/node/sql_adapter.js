/**
 * Full-Engine SQL Adapters (`pg.Pool` and `better-sqlite3` API compatibility)
 * built on top of YazaBaseClient so existing Node.js / Express / Fastify / Next.js apps
 * can swap databases without rewriting query call-sites.
 */

function normalizePgPlaceholders(sql, values = []) {
  let out = '';
  const expanded = [];
  let i = 0;
  let inSingle = false;
  let inDouble = false;

  while (i < sql.length) {
    const ch = sql[i];
    if (ch === "'" && !inDouble) {
      out += ch;
      if (inSingle && i + 1 < sql.length && sql[i + 1] === "'") {
        out += "'";
        i += 2;
        continue;
      }
      inSingle = !inSingle;
      i++;
    } else if (ch === '"' && !inSingle) {
      inDouble = !inDouble;
      out += ch;
      i++;
    } else if (!inSingle && !inDouble && ch === '$' && i + 1 < sql.length && /[1-9]/.test(sql[i + 1])) {
      let j = i + 1;
      while (j < sql.length && /[0-9]/.test(sql[j])) j++;
      const idx = parseInt(sql.slice(i + 1, j), 10) - 1;
      if (idx < 0 || idx >= values.length) {
        throw new Error(`Missing bind parameter for $${idx + 1}`);
      }
      out += '?';
      expanded.push(values[idx]);
      i = j;
    } else {
      out += ch;
      i++;
    }
  }
  return { sql: out, params: expanded.length > 0 ? expanded : values };
}

class PgCompatPool {
  constructor(client) {
    this._client = client;
  }

  query(sqlOrConfig, values = []) {
    const sql = typeof sqlOrConfig === 'string' ? sqlOrConfig : sqlOrConfig.text;
    const rawParams = typeof sqlOrConfig === 'string' ? values : sqlOrConfig.values || [];
    const norm = normalizePgPlaceholders(sql, rawParams);
    const rows = this._client.query(norm.sql, norm.params);
    return Promise.resolve({
      rows,
      rowCount: rows.length,
    });
  }

  connect() {
    const self = this;
    return Promise.resolve({
      query: (sqlOrConfig, values) => self.query(sqlOrConfig, values),
      release: () => {},
    });
  }

  end() {
    this._client.close();
    return Promise.resolve();
  }
}

class SqliteCompatDatabase {
  constructor(client) {
    this._client = client;
  }

  prepare(sql) {
    const client = this._client;
    return {
      run(...params) {
        client.query(sql, params);
        return { changes: 1 };
      },
      get(...params) {
        const rows = client.query(sql, params);
        return rows.length > 0 ? rows[0] : undefined;
      },
      all(...params) {
        return client.query(sql, params);
      },
    };
  }

  exec(sql) {
    const stmts = sql
      .split(';')
      .map((s) => s.trim())
      .filter(Boolean);
    for (const st of stmts) {
      this._client.query(st + ';');
    }
    return this;
  }

  close() {
    this._client.close();
  }
}

module.exports = {
  PgCompatPool,
  SqliteCompatDatabase,
  normalizePgPlaceholders,
};
