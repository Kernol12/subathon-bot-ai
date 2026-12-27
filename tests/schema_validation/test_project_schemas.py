#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check actual repository artifacts with the admitted real standards libraries."""
import base64
import copy
import hashlib
import importlib.util
import json
from pathlib import Path
import runpy
import sys
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]
SCHEMAS = ROOT / "schemas"
# Every registered OpenAPI package: (directory, document URI, case file, case variable).
# Each gets the same checks; the inventory test refuses any unregistered schema file.
HTTP_PACKAGES = (
    (SCHEMAS / "http/reference-v1", "https://schemas.subathon.invalid/reference-v1/api.json",
     "schema_cases.py", "OPENAPI_CASES"),
    (SCHEMAS / "http/api-v1", "https://schemas.subathon.invalid/api-v1/api.json",
     "api_v1_cases.py", "API_V1_CASES"),
)
DRAFT_URI = "https://json-schema.org/draft/2020-12/schema"
SCENE_FILES = {
    "common": "common/v1/wire-primitives.schema.json",
    **{name: f"scene/v1/{name}.schema.json" for name in
       ("document", "bindings", "assets", "package", "revision")},
}
SCENE_ID_BASE = "https://schemas.subathon.invalid/"
SCENE_IDS = {name: SCENE_ID_BASE + relative for name, relative in SCENE_FILES.items()}
SCENE_CASES = Path(__file__).parent / "fixtures/scene/v1/cases.json"

# Only structural OpenAPI children are visited. Example values and metadata stay data;
# real Schema Objects delegate child traversal to the selected Draft resource API.
OAS_CHILDREN = {
    "Document": (("paths", "map", "PathItem"), ("webhooks", "map", "PathItem"),
                 ("components", "one", "Components")),
    "Components": (("schemas", "map", "Schema"), ("responses", "map", "Response"),
                   ("parameters", "map", "Parameter"), ("requestBodies", "map", "RequestBody"),
                   ("headers", "map", "Header"), ("examples", "map", "Example"),
                   ("securitySchemes", "map", "SecurityScheme"), ("pathItems", "map", "PathItem"),
                   ("callbacks", "map", "Callback"), ("links", "map", "Link")),
    "PathItem": tuple((method, "one", "Operation") for method in
                      ("get", "put", "post", "delete", "options", "head", "patch", "trace"))
                + (("parameters", "array", "Parameter"),),
    "Operation": (("parameters", "array", "Parameter"), ("requestBody", "one", "RequestBody"),
                  ("responses", "map", "Response"), ("callbacks", "map", "Callback")),
    "Response": (("headers", "map", "Header"), ("content", "map", "MediaType")),
    "Parameter": (("schema", "one", "Schema"), ("content", "map", "MediaType"),
                  ("examples", "map", "Example")),
    "Header": (("schema", "one", "Schema"), ("content", "map", "MediaType"),
               ("examples", "map", "Example")),
    "RequestBody": (("content", "map", "MediaType"),),
    "MediaType": (("schema", "one", "Schema"), ("examples", "map", "Example"),
                  ("encoding", "map", "Encoding")),
    "Encoding": (("headers", "map", "Header"),),
}


def unique_object(pairs):
    result = {}
    for name, value in pairs:
        if name in result:
            raise ValueError("Duplicate decoded JSON object member")
        result[name] = value
    return result


def invalid_constant(_value):
    raise ValueError("Non-JSON numeric constant")


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique_object,
                      parse_constant=invalid_constant)



def change_scene_fixture(instance, operation):
    """Apply the three authored fixture deltas to an isolated instance."""
    op, pointer = operation["op"], operation["path"]
    if op not in {"add", "remove", "replace"} or not pointer.startswith("/"):
        raise ValueError("Unsupported Scene fixture delta")
    tokens = [part.replace("~1", "/").replace("~0", "~") for part in pointer[1:].split("/")]
    parent = instance
    for token in tokens[:-1]:
        parent = parent[int(token)] if isinstance(parent, list) else parent[token]
    key = tokens[-1]
    if isinstance(parent, list):
        key = len(parent) if key == "-" and op == "add" else int(key)
        if not 0 <= key <= len(parent) - (op != "add"):
            raise ValueError("Scene fixture array index out of range")
        if op == "add":
            parent.insert(key, copy.deepcopy(operation["value"]))
            return
    if op == "remove":
        del parent[key]
    else:
        if op == "replace" and isinstance(parent, dict) and key not in parent:
            raise ValueError("Scene fixture replace target is absent")
        parent[key] = copy.deepcopy(operation["value"])


def scene_fixture_instances(data):
    """Expand each case before validation without mutating its authored base."""
    seen = {}
    for case in data["cases"]:
        name = case["id"]
        if name in seen:
            raise ValueError("Duplicate Scene fixture ID")
        if "base" in case:
            target, base = seen[case["base"]]
            instance = copy.deepcopy(base)
            for operation in case["changes"]:
                change_scene_fixture(instance, operation)
        else:
            target = case["target"]
            if "rawJson" in case:
                instance = json.loads(case["rawJson"], object_pairs_hook=unique_object,
                                      parse_constant=invalid_constant)
            else:
                instance = case["instance"]
        seen[name] = (target, instance)
        expected = case["expect"]["structural"]
        if expected not in {"valid", "invalid"}:
            raise ValueError("Unknown Scene structural expectation")
        yield name, target, instance, expected


def openapi_nodes(value, role="Document"):
    """Yield raw Schema Objects and structural references, without following aliases."""
    if role == "Schema":
        yield "schema", value
        return
    if not isinstance(value, dict):
        return  # The real OpenAPI structural validator reports malformed objects.
    if (role in {"MediaType", "Parameter", "Header", "Components"}
            and ("example" in value or "examples" in value)):
        yield "inline_example", None
    if role == "Example" and "value" in value:
        yield "inline_example", None
    if "$ref" in value:
        yield "reference", value["$ref"]
        return
    if role == "Callback":
        children = ((child, "PathItem") for child in value.values())
    else:
        children = []
        for name, shape, child_role in OAS_CHILDREN.get(role, ()):
            child = value.get(name)
            if shape == "map" and isinstance(child, dict):
                children.extend((member, child_role) for member in child.values())
            elif shape == "array" and isinstance(child, list):
                children.extend((member, child_role) for member in child)
            elif shape == "one" and child is not None:
                children.append((child, child_role))
    for child, child_role in children:
        yield from openapi_nodes(child, child_role)


class HttpPackage:
    """One registered OpenAPI package with its own registry, examples and cases."""

    def __init__(self, directory, uri, cases_file, cases_name, official, resource_spec):
        self.directory = directory
        self.uri = uri
        self.api = read_json(directory / "api.json")
        self.manifest = read_json(directory / "manifest.json")
        self.component_pointers = {"/components/schemas/" + name
                                   for name in self.api["components"]["schemas"]}
        self.registry = official.with_resources((
            (uri, resource_spec.create_resource(self.api)),
        ))
        self.schemas = [value for kind, value in openapi_nodes(self.api) if kind == "schema"]
        self.examples = []
        for binding in self.manifest["examples"]:
            path = (directory / binding["path"]).resolve()
            if not path.is_relative_to(directory.resolve()):
                raise ValueError("Repository example path leaves the schema package")
            self.examples.append((path, binding))
        fixtures = runpy.run_path(str(Path(__file__).with_name(cases_file)))
        self.openapi_cases = fixtures[cases_name]


class RepositorySchemas(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # This stdlib-only admission precedes every candidate import; -S prevents .pth
        # startup and only the admitted SDK directory is appended afterward.
        location = ROOT / "tools/schema_validation/check_dependencies.py"
        spec = importlib.util.spec_from_file_location("schema_dependencies", location)
        admission = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(admission)
        sdk = admission.check_sdk_metadata(ROOT)
        sys.path.append(str(sdk))

        from jsonschema import Draft202012Validator
        from jsonschema.exceptions import ValidationError
        from jsonschema_path import SchemaPath
        from jsonschema_path.accessors import SchemaAccessor
        from openapi_schema_validator import OAS31Validator
        from openapi_schema_validator._specifications import REGISTRY as official
        from openapi_spec_validator import OpenAPIV31SpecValidator
        from referencing import Registry
        from referencing.exceptions import NoSuchResource
        from referencing.jsonschema import DRAFT202012

        def deny(uri):
            raise NoSuchResource(ref=uri)

        cls.Draft = Draft202012Validator
        cls.OAS = OAS31Validator
        cls.ValidationError = ValidationError
        cls.SchemaPath = SchemaPath
        cls.SchemaAccessor = SchemaAccessor
        cls.resource_spec = DRAFT202012
        cls.official = Registry(retrieve=deny).with_resources(
            (uri, official[uri]) for uri in official)
        cls.packages = [HttpPackage(*entry, cls.official, DRAFT202012) for entry in HTTP_PACKAGES]
        cls.scene = {name: read_json(SCHEMAS / path) for name, path in SCENE_FILES.items()}
        cls.scene_registry = Registry(retrieve=deny).with_resources(
            (SCENE_IDS[name], DRAFT202012.create_resource(document))
            for name, document in cls.scene.items()
        )
        cls.NoSuchResource = NoSuchResource

        # Reuse the admitted real bundled metaschema instead of the SDK's lazy URL
        # wrapper. The semantic validator and all assertion evaluation stay genuine.
        raw = (sdk / "openapi_spec_validator/resources/schemas/v3.1/schema.json").read_bytes()
        if (len(raw) != 34260 or hashlib.sha256(raw).hexdigest()
                != "e7cb616a2a10849a166c4e4a93c62c56cfea02cc00eadf287e2fb875e7124098"):
            raise ValueError("Bundled OpenAPI metaschema differs from its admitted artifact")
        structural = Draft202012Validator(json.loads(raw), registry=cls.official)

        class OfflineOpenAPI(OpenAPIV31SpecValidator):
            schema_validator = structural

        cls.OpenAPI = OfflineOpenAPI

    def specification(self, package, document):
        registry = self.official.with_resource(package.uri,
                                               self.resource_spec.create_resource(document))
        accessor = self.SchemaAccessor(document, registry.resolver(base_uri=package.uri),
                                       resolved_cache_maxsize=0)
        return self.OpenAPI(self.SchemaPath(accessor))

    def instance_validator(self, package, pointer):
        self.assertIn(pointer, package.component_pointers,
                      "Example target must be an admitted actual component schema")
        return self.OAS({"$ref": package.uri + "#" + pointer}, registry=package.registry)

    def schema_nodes(self, schema):
        yield schema
        for child in self.resource_spec.create_resource(schema).subresources():
            yield from self.schema_nodes(child.contents)

    def schema_references(self, schema):
        for node in self.schema_nodes(schema):
            if isinstance(node, dict) and "$ref" in node:
                yield node["$ref"]

    def test_inventory_includes_every_actual_schema_target_and_example(self):
        schema_files = {path.resolve() for path in SCHEMAS.rglob("*.json")}
        package_files = set()
        self.assertEqual(len({p.uri for p in self.packages}), len(self.packages))
        for package in self.packages:
            with self.subTest(package=package.directory.name):
                self.assertEqual(package.manifest["documents"],
                                 [{"path": "api.json", "kind": "openapi31"}])
                example_files = {path.resolve()
                                 for path in (package.directory / "examples").glob("*.json")}
                declared_examples = [path for path, _binding in package.examples]
                self.assertEqual(set(declared_examples), example_files)
                bindings = [(path, binding["schema_document"], binding["schema_pointer"])
                            for path, binding in package.examples]
                self.assertEqual(len(bindings), len(set(bindings)))
                has_inline_examples = any(kind == "inline_example"
                                          for kind, _value in openapi_nodes(package.api))
                has_inline_examples = has_inline_examples or any(
                    "example" in node or "examples" in node
                    for schema in package.schemas for node in self.schema_nodes(schema)
                    if isinstance(node, dict))
                self.assertFalse(has_inline_examples,
                                 "Add explicit bindings/cases for newly introduced inline examples")
                components = set(package.api["components"]["schemas"])
                for validity in (True, False):
                    self.assertEqual({target for _name, target, _value, valid
                                      in package.openapi_cases if valid is validity}, components)
                names = [name for name, _target, _value, _valid in package.openapi_cases]
                self.assertEqual(len(names), len(set(names)))
                package_files |= example_files | {
                    (package.directory / "api.json").resolve(),
                    (package.directory / "manifest.json").resolve()}
        scene_files = {(SCHEMAS / path).resolve() for path in SCENE_FILES.values()}
        self.assertEqual(schema_files, package_files | scene_files)

    def test_whole_openapi_and_each_schema_definition(self):
        for package in self.packages:
            with self.subTest(package=package.directory.name):
                self.specification(package, package.api).validate()
            for schema in package.schemas:
                with self.subTest(package=package.directory.name, schema=schema):
                    self.OAS.check_schema(schema)

    def test_invalid_openapi_document_is_rejected(self):
        for package in self.packages:
            with self.subTest(package=package.directory.name):
                invalid = copy.deepcopy(package.api)
                del invalid["info"]["version"]  # OpenAPI requires info.version.
                with self.assertRaises(self.ValidationError):
                    self.specification(package, invalid).validate()

    def test_all_current_references_resolve_without_retrieval(self):
        for package in self.packages:
            references = [value for kind, value in openapi_nodes(package.api)
                          if kind == "reference"]
            for schema in package.schemas:
                references.extend(self.schema_references(schema))
            for reference in references:
                with self.subTest(package=package.directory.name, reference=reference):
                    self.assertIsInstance(reference, str)
                    self.assertTrue(reference.startswith("#"),
                                    "Review a new external-resource policy")
                    package.registry.resolver(base_uri=package.uri).lookup(reference)
    def test_scene_metaschemas_and_all_references(self):
        for name, document in self.scene.items():
            with self.subTest(resource=name):
                uri = SCENE_IDS[name]
                self.assertEqual(document["$schema"], DRAFT_URI)
                self.assertEqual(document["$id"], uri)
                self.Draft.check_schema(document)
                resolver = self.scene_registry.resolver(base_uri=uri)
                for node in self.schema_nodes(document):
                    if not isinstance(node, dict):
                        continue
                    if node is not document:
                        self.assertNotIn("$id", node)
                    self.assertFalse({"$anchor", "$dynamicAnchor", "$dynamicRef"} & node.keys())
                    if "$ref" in node:
                        reference = node["$ref"]
                        base, marker, pointer = reference.partition("#")
                        self.assertTrue(base or marker, reference)
                        if marker:
                            self.assertTrue(pointer.startswith("/$defs/"), reference)
                        self.assertTrue(not base or base in SCENE_IDS.values(), reference)
                        self.assertIsInstance(resolver.lookup(reference).contents, (dict, bool))
        for missing in (SCENE_ID_BASE + "scene/v1/absent.schema.json",
                        "https://unregistered.invalid/resource.json"):
            with self.subTest(missing=missing), self.assertRaises(self.NoSuchResource):
                self.scene_registry.get_or_retrieve(missing)

    def test_independent_scene_cases(self):
        coverage = {"valid": set(), "invalid": set()}
        # Later-phase expectations stay as source oracles for their owners.
        for name, target, instance, expected in scene_fixture_instances(read_json(SCENE_CASES)):
            with self.subTest(case=name, expected=expected):
                resource, fragment, pointer = target.partition("#")
                uri = SCENE_IDS[resource]
                if fragment:
                    self.assertTrue(pointer.startswith("/$defs/"), target)
                reference = uri + fragment + pointer
                self.scene_registry.resolver().lookup(reference)
                validator = self.Draft({"$ref": reference}, registry=self.scene_registry)
                if expected == "valid":
                    validator.validate(instance)
                else:
                    with self.assertRaises(self.ValidationError):
                        validator.validate(instance)
                coverage[expected].add(resource)
        for resources in coverage.values():
            self.assertEqual(resources, set(SCENE_FILES))

    def test_all_declared_positive_examples(self):
        for package in self.packages:
            for path, binding in package.examples:
                with self.subTest(package=package.directory.name, example=path.name):
                    self.assertEqual(binding["schema_document"], "api.json")
                    self.instance_validator(package, binding["schema_pointer"]).validate(
                        read_json(path))

    def test_independent_component_examples(self):
        for package in self.packages:
            for name, target, value, valid in package.openapi_cases:
                with self.subTest(package=package.directory.name, case=name,
                                  expected_valid=valid):
                    validator = self.instance_validator(package, "/components/schemas/" + target)
                    if valid:
                        validator.validate(value)
                    else:
                        with self.assertRaises(self.ValidationError):
                            validator.validate(value)

    def test_scene_transfer_bytes(self):
        """The scene examples carry exactly the bytes that http-api-scenes-v1 section 5 states (#1849).

        Every expected value stands here and none is read from an example.
        """
        directory = SCHEMAS / "http/api-v1/examples"
        paths = sorted(directory.glob("scene-*.json"))
        self.assertEqual(len(paths), 28)
        raw = {path.stem[6:]: path.read_bytes() for path in paths}
        value = {name: json.loads(data, object_pairs_hook=unique_object) for name, data in raw.items()}
        for name, data in raw.items():
            with self.subTest(compact=name):
                self.assertEqual(json.dumps(value[name], ensure_ascii=False, separators=(",", ":")).encode(), data)

        def chunk(kind, data):
            return len(data).to_bytes(4, "big") + kind + data + zlib.crc32(kind + data).to_bytes(4, "big")

        scene = (
            b'{"version":"subathon.scene-upload.v1","content":{"modelVersion":"subathon.scene-document.v1","sceneId":"' + b"1" * 32
            + b'","revisionId":"' + b"2" * 32 + b'","label":"","intendedOutputs":["browser"],"requiredFeatures":[],"canvas":{'
            b'"width":"1920","height":"1080","fit":"aspect-fit","alignX":"0.5","alignY":"0.5","clip":true},"roots":[],"nodes":[],'
            b'"styles":[],"externalReferences":[],"mediaAttachments":[]},"bindings":{"version":'
            b'"subathon.scene-bindings-conditions-timeline.v1","definitions":[]},"files":[]}')
        png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", bytes.fromhex("00000001000000010800000000"))
               + chunk(b"tEXt", b"Note\0" + b"x" * 65454) + chunk(b"IDAT", bytes.fromhex("789c6360000000020001")) + chunk(b"IEND", b""))
        scene_sha = "1eb3ee04b7b993e61bd7f4f4190c81f31e03fa7e587969865a6e001c51cd507d"
        frozen_sha = "709cc70f81300450202907f0481574b28d04f0c6a26891799e039b205cb81011"
        sent = {name: base64.b64decode(value[name]["data"], validate=True)
                for name in ("part-scene", "part-png-0", "part-png-1", "part-changed")}
        for name, data in sent.items():
            self.assertEqual(base64.b64encode(data).decode(), value[name]["data"], name)
        for name, data, length, digest in (
                ("scene", scene, 533, scene_sha), ("upload", raw["upload"], 533, scene_sha), ("part", sent["part-scene"], 533, scene_sha),
                ("png", png, 65538, "25f5f4d711d1d3c64e2eed9d98a1e6112d0136be072a082d8c6b11ed4aabba3e"),
                ("first", sent["part-png-0"], 65536, "a90734422708da3f6d19d2bdcf1a2f99f881ba692bec4bfc46a1aa6340d49029"),
                ("last", sent["part-png-1"], 2, "2e0a44e8a500d7fa7db8bafaeef9bbbf9c0f8cab1bc6ac7cad3a43f0b3ce98a8"),
                ("changed", sent["part-png-0"] + sent["part-changed"], 65538,
                 "acf04a612f4509fe010d756a0e0c7fe6951f29b789936c1910f689a33dc310d8"),
                ("frozen", raw["frozen"], 826, frozen_sha)):
            with self.subTest(item=name):
                self.assertEqual((len(data), hashlib.sha256(data).hexdigest()), (length, digest))
        self.assertEqual((len(raw["part-scene"]), len(raw["part-png-0"])), (723, 87395))
        self.assertEqual((sent["part-png-0"], sent["part-png-1"], sent["part-changed"]), (png[:65536], b"\x60\x82", b"\x60\x83"))
        self.assertNotEqual(png[-4:-1] + b"\x83", zlib.crc32(b"IEND").to_bytes(4, "big"))
        for name in ("begin", "begin-replace"):
            self.assertEqual((value[name]["scene_bytes"], value[name]["scene_sha256"]), ("533", scene_sha), name)
        self.assertEqual((value["state"]["scene_bytes"], value["state"]["revision"]), ("826", frozen_sha))

    def test_nested_scene_values(self):
        """The scene wrappers name Scene schemas without a $ref, so their nested values are checked here (#1849)."""
        examples = SCHEMAS / "http/api-v1/examples"
        values = [("SceneUpload", read_json(examples / "scene-upload.json")), ("SceneFrozen", read_json(examples / "scene-frozen.json"))]
        values += [(target, value) for _name, target, value, valid in self.packages[1].openapi_cases if valid]
        nested = []
        for target, value in values:
            if target in ("SceneUpload", "SceneFrozen"):
                nested += [("document", "#/$defs/SceneContent", value["content"]), ("bindings", "", value["bindings"])]
            if target == "SceneUpload":
                nested += [("assets", "#/$defs/AssetRevision", entry["asset"]) for entry in value["files"]]
            if target == "SceneFrozen":
                nested += [("revision", "#/$defs/Publication", value["publication"])]
                nested += [("assets", "#/$defs/VisualDescriptor", entry["declared"]) for entry in value["assets"]["revisions"]]
        self.assertEqual(len(nested), 12)
        for resource, pointer, value in nested:
            with self.subTest(resource=resource, pointer=pointer):
                self.Draft({"$ref": SCENE_IDS[resource] + pointer}, registry=self.scene_registry).validate(value)


if __name__ == "__main__":
    unittest.main(verbosity=2)
