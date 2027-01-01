import js from "@eslint/js";
import reactHooks from "eslint-plugin-react-hooks";
import reactRefresh from "eslint-plugin-react-refresh";
import globals from "globals";
import tseslint from "typescript-eslint";

export default tseslint.config(
    { ignores: ["**/dist/**", "**/build/**", "**/node_modules/**"] },
    {
        extends: [js.configs.recommended, ...tseslint.configs.recommended],
        files: ["**/*.{ts,tsx}"],
        languageOptions: {
            ecmaVersion: 2020,
            globals: {
                ...globals.browser,
                ...globals.node,
                ...globals.es2020,
            },
        },
        rules: {
            "@typescript-eslint/no-explicit-any": "warn",
            "no-unused-vars": "off",
            "@typescript-eslint/no-unused-vars": ["warn", { argsIgnorePattern: "^t_" }],
        },
    },
    {
        files: ["frontend/src/**/*.{ts,tsx}"],
        plugins: {
            "react-hooks": reactHooks,
            "react-refresh": reactRefresh,
        },
        rules: {
            ...reactHooks.configs.recommended.rules,
            "react-refresh/only-export-components": ["warn", { allowConstantExport: true }],
        },
    },
    // Naming conventions
    {
        files: ["**/*.{ts,tsx}"],
        languageOptions: { parserOptions: { projectService: true, tsconfigRootDir: import.meta.dirname } },
        rules: {
            "@typescript-eslint/naming-convention": [
                "warn",
                { selector: "variable", format: ["snake_case", "UPPER_CASE"] },
                { selector: "variable", types: ["function"], format: ["camelCase", "PascalCase"] },
                { selector: "parameter", format: ["snake_case"], prefix: ["t_"], leadingUnderscore: "allow" },
                { selector: "parameter", modifiers: ["destructured"], format: null },
                { selector: "function", format: ["camelCase", "PascalCase"] },
                { selector: "typeLike", format: ["PascalCase"] },
                { selector: "memberLike", format: ["snake_case", "UPPER_CASE"], leadingUnderscore: "allow" },
                { selector: "memberLike", types: ["function"], format: ["camelCase", "PascalCase"] },
                { selector: "memberLike", modifiers: ["requiresQuotes"], format: null },
            ],
        },
    },
);
