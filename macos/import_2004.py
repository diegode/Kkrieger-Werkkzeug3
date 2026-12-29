"""Extract the game document from the April 2004 .kkrieger executable."""

import argparse
from hashlib import sha256
from pathlib import Path
from tempfile import NamedTemporaryFile


EXE_SHA256 = "ac2192b740c57125067a29d2e0ea6d95b222543398188c5f67bbf01157622685"
DATA_SHA256 = "503c9cda010801a5df95928574f2b9abf40f270396444a2ac79a5c5f233bf0c2"


def extract(executable):
    if len(executable) != 97280 or sha256(executable).hexdigest() != EXE_SHA256:
        raise ValueError("Expected the 97,280-byte April 2004 pno0001.exe")

    from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
    from unicorn.x86_const import UC_X86_REG_EDI, UC_X86_REG_EIP, UC_X86_REG_ESP

    # This release has a single flat kkrunchy section. Stop the decompressor
    # before import resolution. No Windows services or host calls are mapped.
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(0x7C0000, 0xD87000)
    cpu.mem_write(0x7C0000, executable)
    cpu.mem_map(0x02000000, 0x10000)
    cpu.reg_write(UC_X86_REG_ESP, 0x0200FFFC)
    end = 0x7D7AB4
    cpu.emu_start(0x7D7A0C, end, timeout=20_000_000, count=160_000_000)
    if cpu.reg_read(UC_X86_REG_EIP) != end or cpu.reg_read(UC_X86_REG_EDI) != 0x83F80C:
        raise ValueError("The game data did not finish decompressing")

    # From the song's length word through the last spline key.
    payload = bytes(cpu.mem_read(0x82168C, 121767))
    if sha256(payload).hexdigest() != DATA_SHA256:
        raise ValueError("Unexpected game document checksum")
    return b"KK04" + payload


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.executable.resolve() == args.output.resolve():
        parser.error("Choose a separate output file")
    try:
        with args.executable.open("rb") as source:
            data = extract(source.read(97281))
    except (OSError, ValueError, ImportError) as error:
        parser.error(str(error))

    args.output.parent.mkdir(exist_ok=True, parents=True)
    with NamedTemporaryFile(dir=args.output.parent, delete=False) as temp:
        temp.write(data)
    Path(temp.name).replace(args.output)
    print(f"Imported {len(data) - 4:,} bytes of game data into {args.output}")


if __name__ == "__main__":
    main()
