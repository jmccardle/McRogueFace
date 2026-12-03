#!/usr/bin/env python3
"""Merge JUnit files into one: tools/ci_junit_merge.py OUT.xml IN.xml [IN.xml ...]"""
import sys
import xml.etree.ElementTree as ET

out, ins = sys.argv[1], sys.argv[2:]
root = ET.Element("testsuites")
for f in ins:
    root.extend(ET.parse(f).getroot().iter("testsuite"))
ET.ElementTree(root).write(out, encoding="utf-8", xml_declaration=True)
