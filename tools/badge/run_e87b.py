import os, sys
sys.path.insert(0, r"C:\Users\<user>\e87lib")
sys.path.insert(0, r"C:\Users\<user>\r09lib")  # working bleak (+async_timeout), checked first
from e87_badge.cli import main
main()
