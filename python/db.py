import sqlite3
from contextlib import contextmanager
from datetime import datetime

DB_NAME = "attendance.db"


@contextmanager
def connection():
    """Yield a configured connection; always commit/rollback AND close.

    Two reasons this exists:
      * SQLite PRAGMAs are per-connection, so busy_timeout / foreign_keys must
        be set on every connection, not just the one in init_db().
      * An exception must not leak an open connection -- it holds the write lock
        and every later call then fails with "database is locked".
    """
    conn = sqlite3.connect(DB_NAME, timeout=5.0)   # 5 s busy timeout
    conn.execute("PRAGMA foreign_keys=ON;")
    try:
        yield conn
        conn.commit()
    except Exception:
        conn.rollback()
        raise
    finally:
        conn.close()


def init_db():
    conn = sqlite3.connect(DB_NAME)
    conn.execute("PRAGMA journal_mode=WAL;")       # persistent database setting
    conn.close()

    with connection() as conn:
        cursor = conn.cursor()
        cursor.execute("""
            CREATE TABLE IF NOT EXISTS users (
                id INTEGER PRIMARY KEY,
                slot_id INTEGER UNIQUE,
                name TEXT
            )""")
        cursor.execute("""
            CREATE TABLE IF NOT EXISTS attendance (
                id INTEGER PRIMARY KEY,
                user_id INTEGER,
                timestamp TEXT,
                event_type TEXT,
                FOREIGN KEY (user_id) REFERENCES users (id)
            )""")
        cursor.execute("""
            CREATE TABLE IF NOT EXISTS enrollment_state (
                id INTEGER PRIMARY KEY,
                name TEXT
            )""")


def generate_next_slot_id():
    # start at slot 1: slot 0 is dropped from the serial contract (the firmware
    # omits a zero slot), so it must never be handed out
    with connection() as conn:
        row = conn.execute("SELECT COALESCE(MAX(slot_id), 0) + 1 FROM users").fetchone()
        return row[0]


def register_user(slot_id, name):
    with connection() as conn:
        conn.execute("INSERT INTO users (slot_id, name) VALUES (?, ?)", (slot_id, name))


def log_attendance(slot_id):
    with connection() as conn:
        cursor = conn.cursor()

        user_id = cursor.execute("SELECT id FROM users WHERE slot_id = ?", (slot_id,)).fetchone()
        if not user_id:
            return "UNKNOWN_USER"

        if not _cooldown_check(cursor, user_id[0]):
            return "COOLDOWN_ACTIVE"

        timestamp = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        event_type = _state_check(cursor, user_id[0], datetime.now().strftime("%Y-%m-%d"))
        cursor.execute(
            "INSERT INTO attendance (user_id, timestamp, event_type) VALUES (?, ?, ?)",
            (user_id[0], timestamp, event_type),
        )
        return f"SUCCESS_{event_type}"


def _cooldown_check(cursor, user_id):
    last_log = cursor.execute(
        "SELECT timestamp FROM attendance WHERE user_id = ? ORDER BY id DESC LIMIT 1", (user_id,)
    ).fetchone()
    if not last_log:
        return True
    last_timestamp = datetime.strptime(last_log[0], "%Y-%m-%d %H:%M:%S")
    return (datetime.now() - last_timestamp).total_seconds() >= 15


def _state_check(cursor, user_id, date):
    last_log = cursor.execute(
        "SELECT event_type FROM attendance WHERE user_id = ? AND timestamp LIKE ? ORDER BY id DESC LIMIT 1",
        (user_id, f"{date}%"),
    ).fetchone()
    if not last_log:
        return "IN"
    return "OUT" if last_log[0] == "IN" else "IN"


def enroll(name):
    with connection() as conn:
        conn.execute("DELETE FROM enrollment_state")
        conn.execute("INSERT INTO enrollment_state (name) VALUES (?)", (name,))


def get_enrollment_state():
    with connection() as conn:
        row = conn.execute("SELECT name FROM enrollment_state LIMIT 1").fetchone()
        return row[0] if row else None


def clear_enrollment_state():
    with connection() as conn:
        conn.execute("DELETE FROM enrollment_state")


def get_users():
    with connection() as conn:
        return conn.execute("SELECT name, slot_id FROM users").fetchall()


def get_attendance_logs():
    with connection() as conn:
        return conn.execute(
            "SELECT name, event_type, timestamp FROM users JOIN attendance "
            "ON users.id = attendance.user_id ORDER BY attendance.timestamp DESC"
        ).fetchall()


def get_daily_attendance(date=None):
    """One row per user per day: IN and OUT side by side (manual-sheet view).

    The attendance table stays an append-only event log (audit trail); this is a
    derived read -- time_in = first IN of the day, time_out = last OUT of the day.
    So a re-scan never overwrites or appends to the sheet: it just updates the
    displayed times. Nothing is lost.
    """
    if date is None:
        date = datetime.now().strftime("%Y-%m-%d")
    with connection() as conn:
        return conn.execute(
            """
            SELECT u.name,
                   MIN(CASE WHEN a.event_type = 'IN'  THEN a.timestamp END) AS time_in,
                   MAX(CASE WHEN a.event_type = 'OUT' THEN a.timestamp END) AS time_out
            FROM users u
            LEFT JOIN attendance a
                   ON a.user_id = u.id AND a.timestamp LIKE ?
            GROUP BY u.id, u.name
            ORDER BY u.name
            """,
            (f"{date}%",),
        ).fetchall()


def get_attendance_sessions(date=None):
    """One row per visit: an IN together with the OUT that closes it.

    Same append-only `attendance` log as get_daily_attendance(), but grouped
    into visits instead of per person. A person who scans IN -> OUT -> IN gets
    two rows, so a re-entry shows up on the sheet instead of silently moving
    the old row's Time Out. Newest visit first.

    Grouping: a running count of INs per user (window function) numbers each
    visit; an OUT never starts a new group, so it lands in the visit opened by
    the most recent IN for that user.
    """
    if date is None:
        date = datetime.now().strftime("%Y-%m-%d")
    with connection() as conn:
        return conn.execute(
            """
            WITH ev AS (
                SELECT a.id, a.user_id, u.name, a.timestamp, a.event_type,
                       SUM(CASE WHEN a.event_type = 'IN' THEN 1 ELSE 0 END)
                           OVER (PARTITION BY a.user_id ORDER BY a.id) AS grp
                FROM attendance a
                JOIN users u ON u.id = a.user_id
                WHERE a.timestamp LIKE ?
            ),
            visits AS (
                SELECT user_id, name, grp,
                       MIN(CASE WHEN event_type = 'IN'  THEN timestamp END) AS time_in,
                       MAX(CASE WHEN event_type = 'OUT' THEN timestamp END) AS time_out,
                       MAX(id) AS last_id
                FROM ev
                GROUP BY user_id, name, grp
            )
            SELECT name, time_in, time_out
            FROM visits
            ORDER BY last_id DESC
            """,
            (f"{date}%",),
        ).fetchall()
