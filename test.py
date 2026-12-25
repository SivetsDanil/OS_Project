import os
import select
import subprocess
import tempfile
import time
from pathlib import Path

root = Path(__file__).resolve().parent
buffers = {}


def start(program, *args):
    p = subprocess.Popen([root / program, *args], cwd=workdir, stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    buffers[p] = b""
    return p


def expect(p, phrase):
    deadline = time.monotonic() + 5
    lines = []
    while True:
        if b"\n" in buffers[p]:
            line, buffers[p] = buffers[p].split(b"\n", 1)
            lines.append(line.decode())
            if phrase in lines[-1]:
                return lines
            continue
        left = deadline - time.monotonic()
        if left <= 0 or not select.select([p.stdout], [], [], left)[0]:
            break
        chunk = os.read(p.stdout.fileno(), 8192)
        if not chunk:
            break
        buffers[p] += chunk
    raise RuntimeError(f"{p.args}: ожидалось «{phrase}», получено {lines}")


def command(p, text):
    p.stdin.write((text + "\n").encode())
    p.stdin.flush()


def login(name):
    p = start("client", name)
    expect(p, "Вход: " + name)
    return p


def check(p, query, expected):
    command(p, query)
    lines = expect(p, "Найдено: ")
    actual = [line.split("] ", 1)[1] for line in lines if "] " in line and " -> " in line]
    assert lines[-1].strip() == f"Найдено: {len(expected)}", lines
    assert actual == expected, (query, expected, actual)


def test():
    server = start("server")
    expect(server, "Сервер запущен")
    alice, bob, eve = login("alice"), login("bob"), login("eve")
    duplicate = start("client", "alice")
    expect(duplicate, "Логин уже занят")
    status = duplicate.wait(timeout=3)
    assert status != 0

    first = "alice -> bob: привет мир"
    second = "bob -> alice: ответ"
    command(alice, "send bob привет мир")
    expect(alice, "Отправлено: bob")
    expect(bob, first)
    command(bob, "send alice ответ")
    expect(bob, "Отправлено: alice")
    expect(alice, second)
    check(eve, "history", [])
    check(eve, "history bob", [])
    check(eve, "search * привет", [])
    check(alice, "history bob", [first, second])
    check(alice, "history eve", [])
    check(bob, "search alice привет мир", [first])
    check(bob, "search alice мир привет", [])
    check(alice, "search * ответ", [second])
    print("Вход, личная доставка, история и поиск проверены.")

    command(bob, "quit")
    bob.wait(timeout=3)
    command(alice, "send bob недоступно")
    expect(alice, "Нет в сети: bob")
    check(login("bob"), "history alice", [first, second])
    server.terminate()
    server.wait(timeout=3)
    expect(start("server"), "Сервер запущен")
    check(login("alice"), "history", [first, second])
    print("Повторный вход и сохранение истории после перезапуска проверены.")


with tempfile.TemporaryDirectory() as workdir:
    try:
        test()
    finally:
        for p in reversed(buffers):
            if p.poll() is None:
                p.terminate()
                try:
                    p.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    p.kill()
                    p.wait()
